// HLG Handling Adjuster Beta Pre-Final - GTA SA 2.10 arm64 (AML, in-game menu)
#include <cfloat>
#include <cmath>
#include <mod/amlmod.h>
#include <mod/logger.h>
#include <aml-psdk/game_sa/entity/Vehicle.h>
#include <aml-psdk/game_sa/entity/PlayerPed.h>
#include <aml-psdk/game_sa/engine/ModelInfo.h>
#include <aml-psdk/game_sa/engine/VehicleModelInfo.h>
#include <aml-psdk/game_sa/other/HandlingData.h>
#include <aml-psdk/game_sa/entity/Bike.h>
#include <aml-psdk/game_sa/engine/Sprite2d.h>
#include <aml-psdk/game_sa/engine/Font.h>
#include <aml-psdk/game_sa/engine/Hud.h>
#include <aml-psdk/game_sa/engine/OS.h>
#include <aml-psdk/game_sa/engine/RsGlobal.h>
#include "SAUtils/isautils.h"
#include <sys/stat.h>
#include <cstdio>
#include <string>
#include <map>

MYMOD(net.hlg.handling, HLG, 3.0, eroj61175)

// mode: 0 game default, 1 no smoke, 2 single, 3 double
struct PipeEdit { int x = 0, y = 0, z = 0, tilt = 0, turn = 0; };  // cm and degrees
struct Edit { int mode = 0; PipeEdit p[2]; };
static std::map<int, Edit> edits;   // only edited cars are stored
static int selected = 0;
// Edits for one spawned vehicle only; gone when that vehicle despawns
struct Car { unsigned created; int model; Edit e; };
static std::map<CVehicle*, Car> cars;
static bool allModel = false, visible = true;
static ISAUtils* sautils = nullptr;
static int idMenu = -1;
static const char* showNames[] = { "Hidden", "Shown" };
static std::string filePath;
static int curModel = -1, smokeCalls = 0;
static const int DUMMY_EXH2 = 11;   // NRG-500 second pipe
static const char* modeNames[] = { "Default", "No smoke", "Single", "Double" };
static float SW = 1, SH = 1, U = 1;            // screen size, menu unit
static float iconX = 0.05f, iconY = 0.4f;      // fractions of the screen
static bool menuOpen = false;
static int dragTrack = -1; static float downX, downY; static bool moved;
static std::string uiPath, logPath;
// The game takes a POINTER here; passing the colour by value crashed 2.1
static void (*FontColor)(const CRGBA*) = nullptr;

// Crash trail: each step is written once; the last line is where it stopped
static void Log(const char* step)
{
    if(FILE* f = fopen(logPath.c_str(), "a")) { fprintf(f, "%s\n", step); fclose(f); }
}
#define STEP(name) do { static bool done = false; if(!done) { done = true; Log(name); } } while(0)

static void Load()
{
    FILE* f = fopen(filePath.c_str(), "r");
    if(!f) return;
    char line[256]; int id, v[11];
    while(fgets(line, sizeof(line), f))
    {
        int n = sscanf(line, "%d %d %d %d %d %d %d %d %d %d %d %d", &id, v, v+1, v+2, v+3, v+4, v+5, v+6, v+7, v+8, v+9, v+10);
        Edit e;
        if(n == 12)
        {
            e.mode = v[0];
            for(int i = 0; i < 2; ++i) { int* q = v + 1 + i * 5; e.p[i] = { q[0], q[1], q[2], q[3], q[4] }; }
        }
        else if(n == 5)     // beta 1 / 2.1 save: same offset on both pipes, mirrored
        {
            e.mode = v[0];
            e.p[0] = { v[1], v[2], v[3], 0, 0 };
            e.p[1] = { -v[1], v[2], v[3], 0, 0 };
        }
        else continue;
        edits[id] = e;
    }
    fclose(f);
}
static void Save()
{
    std::string tmp = filePath + ".tmp";
    FILE* f = fopen(tmp.c_str(), "w");
    if(!f) return;
    for(auto& it : edits)
    {
        fprintf(f, "%d %d", it.first, it.second.mode);
        for(const PipeEdit& p : it.second.p) fprintf(f, " %d %d %d %d %d", p.x, p.y, p.z, p.tilt, p.turn);
        fprintf(f, "\n");
    }
    fclose(f);
    rename(tmp.c_str(), filePath.c_str());
}
static bool Own(CVehicle* veh)
{
    auto it = cars.find(veh);
    return it != cars.end() && it->second.created == veh->m_nCreationTime && it->second.model == veh->m_nModelIndex;
}
static bool Edited(CVehicle* veh) { return Own(veh) || edits.count(veh->m_nModelIndex); }
static Edit Get(CVehicle* veh)
{
    if(Own(veh)) return cars[veh].e;
    auto it = edits.find(veh->m_nModelIndex);
    return it == edits.end() ? Edit() : it->second;
}
static void Put(CVehicle* veh, const Edit& e)
{
    int model = veh->m_nModelIndex;
    if(!allModel) { cars[veh] = { veh->m_nCreationTime, model, e }; return; }
    bool clean = !e.mode;
    for(const PipeEdit& p : e.p) clean = clean && !p.x && !p.y && !p.z && !p.tilt && !p.turn;
    if(clean) edits.erase(model);
    else edits[model] = e;
    cars.erase(veh);
    Save();
}
static void SaveUi()
{
    if(FILE* f = fopen(uiPath.c_str(), "w")) { fprintf(f, "%f %f %d", iconX, iconY, visible ? 1 : 0); fclose(f); }
}
static void SetVisible(bool on)
{
    visible = on;
    if(!on) { menuOpen = false; dragTrack = -1; }
    if(sautils && idMenu >= 0) *sautils->GetSettingValuePointer(idMenu) = on;
    SaveUi();
}
static void OnShow(int, int value, void*) { SetVisible(value != 0); }
static CVehicleModelInfo* Info(int model) { return (CVehicleModelInfo*)CModelInfo::ms_modelInfoPtrs[model]; }
// Where the game puts pipe i before any edit (522 = NRG-500 has its own second dummy)
static CVector BasePos(int model, int i)
{
    CVector p = Info(model)->m_pVehicleStruct->m_avDummyPos[VEHICLE_EXHAUST_POSN];
    if(i == 1)
    {
        if(model == 522) p = Info(model)->m_pVehicleStruct->m_avDummyPos[DUMMY_EXH2];
        else p.x = -p.x;
    }
    return p;
}
static bool IsDouble(CVehicle* veh, const Edit& e)
{
    if(e.mode) return e.mode == 3;
    return (*(unsigned int*)&veh->m_pHandlingData->m_nModelFlags & VEHICLE_HANDLING_MODEL_DOUBLE_EXHAUST) != 0;
}
static CMatrix* Frame(CVehicle* veh)
{
    if(!veh->IsSubBike()) return veh->m_matrix;
    CBike* bike = (CBike*)veh; bike->CalculateLeanMatrix(); return &bike->m_mLeanMatrix;
}

// ---------- drawing ----------
static void Box(float x, float y, float w, float h, CRGBA c)
{
    CRect r; r.left = x; r.right = x + w; r.top = y; r.bottom = y + h;
    CSprite2d::DrawRect(r, c);
}
static void Text(float x, float y, const char* s, CRGBA c = CRGBA(255, 255, 255, 255))
{
    CFont::SetBackground(0, 0); CFont::SetProportional(1); CFont::SetFontStyle(1);
    CFont::SetOrientation(1); CFont::SetWrapx(SW); CFont::SetEdge(1);
    CFont::SetScale(SH / 900.0f, SH / 450.0f); FontColor(&c);
    CFont::PrintString(x, y, s);
}
// Window layout, shared by drawing and touch. U = 1/100 of screen height.
static const float WW = 66, WH = 85;
static const float rowY[] = { 31, 40, 49, 58, 67 };   // X, Y, Z, tilt, turn
static float MX() { return SW - (WW + 3) * U; }
static float MY() { return 6 * U; }
static void Panel(float x, float y, float w, float h, CRGBA c) { Box(MX() + x * U, MY() + y * U, w * U, h * U, c); }
static void Label(float x, float y, const char* t, CRGBA c = CRGBA(235, 235, 235, 255)) { Text(MX() + x * U, MY() + y * U, t, c); }
static void Button(float x, float y, float w, float h, const char* t, bool on = false)
{
    Panel(x, y, w, h, on ? CRGBA(232, 140, 30, 240) : CRGBA(48, 52, 62, 235));
    Label(x + 1.5f, y + h / 2 - 2, t);
}

// ---------- 3D gizmo ----------
static void Line3D(const CVector& a, const CVector& b, CRGBA c)
{
    CVector p, q;
    if(!CalcScreenCoors(a, &p) || !CalcScreenCoors(b, &q)) return;
    float dx = q.x - p.x, dy = q.y - p.y, len = sqrtf(dx * dx + dy * dy);
    if(len > SW) return;
    float s = SH / 260.0f;
    int n = (int)(len / (s * 0.8f)) + 1;
    for(int i = 0; i <= n; ++i)
        Box(p.x + dx * i / n - s / 2, p.y + dy * i / n - s / 2, s, s, c);
}
static CVector World(CMatrix& m, float x, float y, float z)
{
    CVector p = m.GetPosition(), r = m.GetRight(), f = m.GetForward(), u = m.GetUp(), o;
    o.x = p.x + r.x * x + f.x * y + u.x * z;
    o.y = p.y + r.y * x + f.y * y + u.y * z;
    o.z = p.z + r.z * x + f.z * y + u.z * z;
    return o;
}
static void Pipe(CMatrix& m, CVector o, const PipeEdit& e, bool active)
{
    CRGBA c = active ? CRGBA(255, 220, 0, 255) : CRGBA(170, 170, 170, 200);
    float t = e.tilt * 0.01745f, h = e.turn * 0.01745f, r = 0.07f;
    float dx = sinf(h) * cosf(t), dy = -cosf(h) * cosf(t), dz = sinf(t);               // pipe direction
    float ux = cosf(h), uy = sinf(h), vx = -sinf(h) * sinf(t), vy = cosf(h) * sinf(t), vz = cosf(t);
    auto Ring = [&](int i, float len)
    {
        float a = i * 0.7854f, cs = cosf(a) * r, sn = sinf(a) * r;
        return World(m, o.x + ux * cs + vx * sn + dx * len, o.y + uy * cs + vy * sn + dy * len, o.z + vz * sn + dz * len);
    };
    for(int i = 0; i < 8; ++i)
    {
        Line3D(Ring(i, 0), Ring(i + 1, 0), c);
        Line3D(Ring(i, 0.3f), Ring(i + 1, 0.3f), c);
        if(i % 2 == 0) Line3D(Ring(i, 0), Ring(i, 0.3f), c);
    }
    if(!active) return;
    CVector s = World(m, o.x, o.y, o.z);
    Line3D(s, World(m, o.x + 0.6f, o.y, o.z), CRGBA(255, 40, 40, 255));    // X red
    Line3D(s, World(m, o.x, o.y + 0.6f, o.z), CRGBA(40, 255, 40, 255));    // Y green
    Line3D(s, World(m, o.x, o.y, o.z + 0.6f), CRGBA(60, 120, 255, 255));   // Z blue
    Line3D(s, World(m, o.x + dx * 0.8f, o.y + dy * 0.8f, o.z + dz * 0.8f), CRGBA(255, 0, 255, 255)); // smoke angle
}

DECL_HOOKv(DrawHud)
{
    DrawHud();
    SW = (float)RsGlobal.maximumWidth; SH = (float)RsGlobal.maximumHeight; U = SH / 100.0f;
    CVehicle* veh = FindPlayerVehicle(-1, false);
    curModel = veh ? veh->m_nModelIndex : -1;
    if(!veh || !visible) { menuOpen = false; return; }

    Box(iconX * SW, iconY * SH, 10 * U, 10 * U, CRGBA(232, 140, 30, 235));
    Box(iconX * SW + U / 2, iconY * SH + U / 2, 9 * U, 9 * U, CRGBA(22, 24, 30, 235));
    Text(iconX * SW + 2 * U, iconY * SH + 3 * U, "HLG");
    if(!menuOpen) return;

    char buf[64];
    Panel(-0.5f, -0.5f, WW + 1, WH + 1, CRGBA(232, 140, 30, 200));   // border
    Panel(0, 0, WW, WH, CRGBA(20, 22, 28, 235));
    Panel(0, 0, WW, 8, CRGBA(38, 42, 52, 255));                      // title bar
    snprintf(buf, sizeof(buf), "HLG by eroj61175 | %d", curModel);
    Label(2, 2, buf);
    Button(WW - 20, 0, 11, 8, "Hide");
    Button(WW - 8, 0, 8, 8, " X");

    CVector d = Info(curModel)->m_pVehicleStruct->m_avDummyPos[VEHICLE_EXHAUST_POSN];
    if(d.x == 0 && d.y == 0 && d.z == 0) { Label(2, 14, "No exhaust on this vehicle"); return; }
    Edit e = Get(veh);
    bool dbl = IsDouble(veh, e);
    if(!dbl) selected = 0;

    for(int i = 0; i < 4; ++i) Button(2 + i * 15.6f, 10, 14.8f, 8, modeNames[i], e.mode == i);
    Button(2, 20, 30.5f, 8, "Exhaust 1", selected == 0);
    if(dbl) Button(33.5f, 20, 30.5f, 8, "Exhaust 2", selected == 1);

    const PipeEdit& p = e.p[selected];
    const char* names[] = { "X  side", "Y  length", "Z  height", "Tilt up/down", "Turn left/right" };
    CRGBA cols[] = { CRGBA(255, 90, 90, 255), CRGBA(90, 255, 90, 255), CRGBA(110, 170, 255, 255), CRGBA(255, 120, 255, 255), CRGBA(255, 120, 255, 255) };
    int vals[] = { p.x, p.y, p.z, p.tilt, p.turn };
    for(int i = 0; i < 5; ++i)
    {
        Label(2, rowY[i] + 2, names[i], cols[i]);
        Button(30, rowY[i], 9, 8, "  -");
        snprintf(buf, sizeof(buf), "%+d %s", vals[i], i < 3 ? "cm" : "deg");
        Label(42, rowY[i] + 2, buf);
        Button(55, rowY[i], 9, 8, "  +");
    }
    Button(2, 77, 30.5f, 6, "Reset exhaust");
    Button(33.5f, 77, 30.5f, 6, allModel ? "Edit: ALL same" : "Edit: THIS one", allModel);

    CMatrix* m = Frame(veh);
    if(!m || e.mode == 1) return;
    for(int i = 0; i < (dbl ? 2 : 1); ++i)
    {
        CVector o = BasePos(curModel, i);
        o.x += e.p[i].x * 0.01f; o.y += e.p[i].y * 0.01f; o.z += e.p[i].z * 0.01f;
        Pipe(*m, o, e.p[i], i == selected);
    }
}

// ---------- touch ----------
static void Tap(float px, float py)
{
    float x = (px - MX()) / U, y = (py - MY()) / U;
    if(x > WW - 8 && y < 8) { menuOpen = false; return; }
    if(x > WW - 20 && x < WW - 9 && y < 8) { SetVisible(false); return; }
    CVehicle* veh = FindPlayerVehicle(-1, false);
    if(!veh || curModel < 0) return;
    if(y >= 77 && y < 83 && x > 33) { allModel = !allModel; return; }
    Edit e = Get(veh);
    if(y >= 10 && y < 18) { int i = (int)((x - 2) / 15.6f); if(i < 0 || i > 3) return; e.mode = i; }
    else if(y >= 20 && y < 28) { selected = (x > 33 && IsDouble(veh, e)) ? 1 : 0; return; }
    else if(y >= 77 && y < 83) e.p[selected] = PipeEdit();
    else
    {
        int dir = (x >= 30 && x < 39) ? -1 : (x >= 55 && x < 64) ? 1 : 0, row = -1;
        for(int i = 0; i < 5; ++i) if(y >= rowY[i] && y < rowY[i] + 8) row = i;
        if(!dir || row < 0) return;
        PipeEdit& p = e.p[selected];
        int* v[] = { &p.x, &p.y, &p.z, &p.tilt, &p.turn };
        int lim = row < 3 ? 150 : 90;
        *v[row] += dir * 5;
        if(*v[row] > lim) *v[row] = lim;
        if(*v[row] < -lim) *v[row] = -lim;
    }
    Put(veh, e);
}
static int menuTrack = -1;
DECL_HOOKv(Touch, int action, int track, int x, int y)   // 1 up, 2 down, 3 move
{
    STEP("T touch hook");
    if(action == 2 && curModel >= 0 && visible)
    {
        if(x >= iconX * SW && x <= iconX * SW + 10 * U && y >= iconY * SH && y <= iconY * SH + 10 * U)
        {
            dragTrack = track; downX = x; downY = y; moved = false; return;
        }
        if(menuOpen && x >= MX() && x <= MX() + WW * U && y >= MY() && y <= MY() + WH * U)
        {
            menuTrack = track; Tap(x, y); return;
        }
    }
    if(track == dragTrack)
    {
        if(fabsf(x - downX) > 2 * U || fabsf(y - downY) > 2 * U) moved = true;
        if(moved) { iconX = fminf(fmaxf((x - 5 * U) / SW, 0), 0.92f); iconY = fminf(fmaxf((y - 5 * U) / SH, 0), 0.88f); }
        if(action == 1)
        {
            dragTrack = -1;
            if(!moved) menuOpen = !menuOpen;
            else SaveUi();
        }
        return;
    }
    if(track == menuTrack) { if(action == 1) menuTrack = -1; return; }
    Touch(action, track, x, y);
}

static const PipeEdit* tilting = nullptr;   // set only while our exhaust call runs
static CMatrix* tiltFrame = nullptr;
DECL_HOOKv(AddParticle, void* self, RwV3d* pos, RwV3d* vel, float a, void* fx, float b, float c, float d, unsigned char local)
{
    if(!tilting || !tiltFrame || !vel) { AddParticle(self, pos, vel, a, fx, b, c, d, local); return; }
    CVector r = tiltFrame->GetRight(), f = tiltFrame->GetForward(), u = tiltFrame->GetUp();
    float x = vel->x * r.x + vel->y * r.y + vel->z * r.z;
    float y = vel->x * f.x + vel->y * f.y + vel->z * f.z;
    float z = vel->x * u.x + vel->y * u.y + vel->z * u.z;
    float t = tilting->tilt * 0.01745f, h = tilting->turn * 0.01745f;
    float y1 = y * cosf(t) + z * sinf(t), z1 = -y * sinf(t) + z * cosf(t);
    float x2 = x * cosf(h) - y1 * sinf(h), y2 = x * sinf(h) + y1 * cosf(h);
    RwV3d out;
    out.x = r.x * x2 + f.x * y2 + u.x * z1;
    out.y = r.y * x2 + f.y * y2 + u.y * z1;
    out.z = r.z * x2 + f.z * y2 + u.z * z1;
    AddParticle(self, pos, &out, a, fx, b, c, d, local);
}

DECL_HOOKv(AddExhaust, CVehicle* veh)
{
    int model = veh->m_nModelIndex;
    if(!Edited(veh)) { AddExhaust(veh); return; }
    const Edit e = Get(veh);
    if(e.mode == 1) return;

    CVector& pos = Info(model)->m_pVehicleStruct->m_avDummyPos[VEHICLE_EXHAUST_POSN];
    CVector& pos2 = Info(model)->m_pVehicleStruct->m_avDummyPos[DUMMY_EXH2];
    unsigned int& flags = *(unsigned int*)&veh->m_pHandlingData->m_nModelFlags;
    CVector base[2] = { BasePos(model, 0), BasePos(model, 1) };
    CVector oldPos = pos, oldPos2 = pos2;
    unsigned int oldFlags = flags;
    int count = IsDouble(veh, e) ? 2 : 1;
    if(oldPos.x == 0 && oldPos.y == 0 && oldPos.z == 0) { AddExhaust(veh); return; }
    tiltFrame = Frame(veh);

    // Draw each pipe as a single exhaust, then restore the game data
    flags &= ~(unsigned int)(VEHICLE_HANDLING_MODEL_DOUBLE_EXHAUST | VEHICLE_HANDLING_MODEL_NO_EXHAUST);
    for(int i = 0; i < count; ++i)
    {
        pos.x = base[i].x + e.p[i].x * 0.01f;
        pos.y = base[i].y + e.p[i].y * 0.01f;
        pos.z = base[i].z + e.p[i].z * 0.01f;
        pos2 = pos;    // if a bike part forces a twin, it overlaps on the NRG-500
        tilting = &e.p[i];
        AddExhaust(veh);
    }
    tilting = nullptr;
    pos = oldPos; pos2 = oldPos2; flags = oldFlags;
}

ON_MOD_LOAD()
{
    logger->SetTag("HLG");
    void* game = aml->GetLibHandle("libGTASA.so");
    if(!game) { logger->Error("libGTASA.so missing"); return; }

    std::string dir = std::string(aml->GetAndroidDataPath()) + "/HLG";
    mkdir(dir.c_str(), 0770);
    filePath = dir + "/models.ini";
    logPath = dir + "/crash.log";
    remove(logPath.c_str());
    Log("0 HLG 3.0 loaded");
    uiPath = dir + "/ui.ini";
    Load();
    if(FILE* f = fopen(uiPath.c_str(), "r"))
    {
        int shown = 1;
        if(fscanf(f, "%f %f %d", &iconX, &iconY, &shown) < 2) { iconX = 0.05f; iconY = 0.4f; }
        visible = shown != 0;
        fclose(f);
    }
    sautils = (ISAUtils*)GetInterface("SAUtils");
    if(sautils) idMenu = sautils->AddClickableItem(SetType_Mods, "HLG menu by eroj61175", visible, 0, 1, showNames, OnShow, (void*)nullptr);
    else visible = true;   // no SAUtils: never leave the player without the button

    void* particle = (void*)aml->GetSym(game, "_ZN10FxSystem_c11AddParticleEP5RwV3dS1_fP11FxPrtMult_cfffh");
    if(particle) HOOK(AddParticle, particle);
    else Log("missing: AddParticle, tilt off");
    HOOK(AddExhaust, aml->GetSym(game, "_ZN8CVehicle19AddExhaustParticlesEv"));
    // If the game lacks any function the menu needs, leave the menu off
    const char* need[] = {
        "_ZN4CHud13DrawAfterFadeEv", "_Z14AND_TouchEventiiii",
        "_ZN9CSprite2d8DrawRectERK5CRectRK5CRGBA", "_Z15CalcScreenCoorsRK7CVectorPS_",
        "_ZN5CFont11PrintStringEffPt", "_Z14AsciiToGxtCharPKcPt",
        "_Z17FindPlayerVehicleib", "_ZN5CBike19CalculateLeanMatrixEv" };
    bool ok = true;
    for(const char* n : need)
        if(!aml->GetSym(game, n)) { Log("missing:"); Log(n); ok = false; }
    if(!ok) return;
    *(void**)&FontColor = (void*)aml->GetSym(game, "_ZN5CFont8SetColorE5CRGBA");
    if(!FontColor) { Log("missing: SetColor"); return; }
    HOOK(DrawHud, aml->GetSym(game, "_ZN4CHud13DrawAfterFadeEv"));
    HOOK(Touch, aml->GetSym(game, "_Z14AND_TouchEventiiii"));
    Log("0 hooks installed");
}
