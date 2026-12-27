// HLG Handling Adjuster Beta 2.1.2 - GTA SA 2.10 arm64 (AML, in-game menu)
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
#include <sys/stat.h>
#include <cstdio>
#include <string>
#include <map>

MYMOD(net.hlg.handling, HLG Beta, 2.1.2, HLG)

// mode: 0 game default, 1 no smoke, 2 single, 3 double. x/y/z are offsets in cm.
struct Edit { int mode = 0, x = 0, y = 0, z = 0; };
static std::map<int, Edit> edits;   // only edited cars are stored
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
    int id; Edit e;
    while(fscanf(f, "%d %d %d %d %d", &id, &e.mode, &e.x, &e.y, &e.z) == 5) edits[id] = e;
    fclose(f);
}
static void Save()
{
    std::string tmp = filePath + ".tmp";
    FILE* f = fopen(tmp.c_str(), "w");
    if(!f) return;
    for(auto& p : edits)
        fprintf(f, "%d %d %d %d %d\n", p.first, p.second.mode, p.second.x, p.second.y, p.second.z);
    fclose(f);
    rename(tmp.c_str(), filePath.c_str());
}

static Edit Get(int model) { auto it = edits.find(model); return it == edits.end() ? Edit() : it->second; }
static void Put(int model, const Edit& e)
{
    if(!e.mode && !e.x && !e.y && !e.z) edits.erase(model);
    else edits[model] = e;
    Save();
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
// Menu layout, shared by drawing and touch. Sizes are in U (1/100 of screen height).
static float MX() { return SW - 62 * U; }
static float MY() { return 8 * U; }
static float RowY(int row) { return MY() + (9 + row * 10) * U; }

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
// A wireframe pipe pointing out of the back of the vehicle
static void Pipe(CMatrix& m, float x, float y, float z)
{
    CRGBA c(255, 220, 0, 255);
    for(int i = 0; i < 8; ++i)
    {
        float a = i * 0.7854f, b = (i + 1) * 0.7854f, r = 0.07f;
        CVector a0 = World(m, x + cosf(a) * r, y, z + sinf(a) * r), a1 = World(m, x + cosf(a) * r, y - 0.3f, z + sinf(a) * r);
        Line3D(a0, World(m, x + cosf(b) * r, y, z + sinf(b) * r), c);
        Line3D(a1, World(m, x + cosf(b) * r, y - 0.3f, z + sinf(b) * r), c);
        if(i % 2 == 0) Line3D(a0, a1, c);
    }
}
static void Gizmo(CVehicle* veh, const Edit& e, const CVector& d)
{
    CMatrix* m = veh->m_matrix;
    if(veh->IsSubBike()) { CBike* bike = (CBike*)veh; bike->CalculateLeanMatrix(); m = &bike->m_mLeanMatrix; }
    if(!m) return;
    float x = d.x + e.x * 0.01f, y = d.y + e.y * 0.01f, z = d.z + e.z * 0.01f;
    CVector o = World(*m, x, y, z);
    Line3D(o, World(*m, x + 0.6f, y, z), CRGBA(255, 40, 40, 255));   // X red
    Line3D(o, World(*m, x, y + 0.6f, z), CRGBA(40, 255, 40, 255));   // Y green
    Line3D(o, World(*m, x, y, z + 0.6f), CRGBA(60, 120, 255, 255));  // Z blue
    Pipe(*m, x, y, z);
    bool dbl = e.mode == 3 || (e.mode == 0 && (*(unsigned int*)&veh->m_pHandlingData->m_nModelFlags & VEHICLE_HANDLING_MODEL_DOUBLE_EXHAUST));
    if(dbl) Pipe(*m, -x, y, z);
}

DECL_HOOKv(DrawHud)
{
    STEP("1 draw hook");
    DrawHud();
    STEP("2 game hud drawn");
    SW = (float)RsGlobal.maximumWidth; SH = (float)RsGlobal.maximumHeight; U = SH / 100.0f;
    STEP("3 screen size ok");
    CVehicle* veh = FindPlayerVehicle(-1, false);
    STEP("4 vehicle check ok");
    curModel = veh ? veh->m_nModelIndex : -1;
    if(!veh) { menuOpen = false; return; }          // icon shows only in a vehicle

    STEP("5 drawing icon box");
    Box(iconX * SW, iconY * SH, 10 * U, 10 * U, CRGBA(20, 20, 20, 190));
    STEP("6 drawing icon text");
    Text(iconX * SW + 2 * U, iconY * SH + 3 * U, "HLG");
    STEP("7 icon ok");
    if(!menuOpen) return;
    STEP("8 menu opening");

    CVehicleModelInfo* mi = (CVehicleModelInfo*)CModelInfo::ms_modelInfoPtrs[curModel];
    CVector d = mi->m_pVehicleStruct->m_avDummyPos[VEHICLE_EXHAUST_POSN];
    Edit e = Get(curModel);
    bool has = d.x != 0 || d.y != 0 || d.z != 0;
    STEP("9 drawing 3D axes");
    if(has) Gizmo(veh, e, d);
    STEP("10 axes ok");

    char buf[64];
    Box(MX(), MY(), 60 * U, 60 * U, CRGBA(10, 10, 10, 200));
    snprintf(buf, sizeof(buf), "HLG Beta 2.1.2  car %d  smoke %d", curModel, smokeCalls);
    Text(MX() + 2 * U, MY() + 2 * U, buf);
    Text(MX() + 54 * U, MY() + 2 * U, "X");
    if(!has) { Text(MX() + 2 * U, RowY(0), "No exhaust on this vehicle"); return; }

    for(int i = 0; i < 4; ++i)
    {
        float x = MX() + (2 + i * 14.5f) * U;
        Box(x, RowY(0), 13.5f * U, 8 * U, e.mode == i ? CRGBA(0, 130, 60, 230) : CRGBA(60, 60, 60, 220));
        Text(x + U, RowY(0) + 2 * U, modeNames[i]);
    }
    const char* names[] = { "X left/right", "Y back/front", "Z down/up" };
    CRGBA cols[] = { CRGBA(255, 70, 70, 255), CRGBA(70, 255, 70, 255), CRGBA(90, 150, 255, 255) };
    int vals[] = { e.x, e.y, e.z };
    for(int i = 0; i < 3; ++i)
    {
        float y = RowY(i + 1);
        snprintf(buf, sizeof(buf), "%s  %+d cm", names[i], vals[i]);
        Text(MX() + 2 * U, y + 2 * U, buf, cols[i]);
        Box(MX() + 38 * U, y, 9 * U, 8 * U, CRGBA(60, 60, 60, 220));
        Box(MX() + 49 * U, y, 9 * U, 8 * U, CRGBA(60, 60, 60, 220));
        Text(MX() + 41.5f * U, y + 2 * U, "-");
        Text(MX() + 52.5f * U, y + 2 * U, "+");
    }
    Box(MX() + 2 * U, RowY(4), 56 * U, 8 * U, CRGBA(120, 40, 40, 220));
    Text(MX() + 22 * U, RowY(4) + 2 * U, "Reset");
}

// ---------- touch ----------
static void Tap(float px, float py)
{
    float x = (px - MX()) / U, y = (py - MY()) / U;
    if(x > 50 && y < 8) { menuOpen = false; return; }
    if(curModel < 0 || y < 9) return;
    int row = (int)((y - 9) / 10);
    Edit e = Get(curModel);
    if(row == 0) { int i = (int)((x - 2) / 14.5f); if(i < 0 || i > 3) return; e.mode = i; }
    else if(row <= 3)
    {
        int step = (x >= 38 && x < 47) ? -5 : (x >= 49 && x < 58) ? 5 : 0;
        if(!step) return;
        int& v = row == 1 ? e.x : row == 2 ? e.y : e.z;
        v += step; if(v > 150) v = 150; if(v < -150) v = -150;
    }
    else if(row == 4) e = Edit();
    else return;
    Put(curModel, e);
}
static int menuTrack = -1;
DECL_HOOKv(Touch, int action, int track, int x, int y)   // 1 up, 2 down, 3 move
{
    STEP("T touch hook");
    if(action == 2 && curModel >= 0)
    {
        if(x >= iconX * SW && x <= iconX * SW + 10 * U && y >= iconY * SH && y <= iconY * SH + 10 * U)
        {
            dragTrack = track; downX = x; downY = y; moved = false; return;
        }
        if(menuOpen && x >= MX() && x <= MX() + 60 * U && y >= MY() && y <= MY() + 60 * U)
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
            else if(FILE* f = fopen(uiPath.c_str(), "w")) { fprintf(f, "%f %f", iconX, iconY); fclose(f); }
        }
        return;
    }
    if(track == menuTrack) { if(action == 1) menuTrack = -1; return; }
    Touch(action, track, x, y);
}

DECL_HOOKv(AddExhaust, CVehicle* veh)
{
    int model = veh->m_nModelIndex;
    if(veh == FindPlayerVehicle(-1, false)) ++smokeCalls;

    auto it = edits.find(model);
    if(it == edits.end()) { AddExhaust(veh); return; }
    const Edit& e = it->second;
    if(e.mode == 1) return;

    CVehicleModelInfo* mi = (CVehicleModelInfo*)CModelInfo::ms_modelInfoPtrs[model];
    CVector& pos = mi->m_pVehicleStruct->m_avDummyPos[VEHICLE_EXHAUST_POSN];
    unsigned int& flags = *(unsigned int*)&veh->m_pHandlingData->m_nModelFlags;

    // Change, draw, then restore so other cars and the game data stay untouched
    CVector oldPos = pos;
    unsigned int oldFlags = flags;
    pos.x += e.x * 0.01f;
    pos.y += e.y * 0.01f;
    pos.z += e.z * 0.01f;
    CVector& pos2 = mi->m_pVehicleStruct->m_avDummyPos[DUMMY_EXH2];
    CVector oldPos2 = pos2;
    pos2.x += e.x * 0.01f * (pos2.x * oldPos.x < 0 ? -1 : 1);
    pos2.y += e.y * 0.01f;
    pos2.z += e.z * 0.01f;
    // FCR-900 and BF-400 parts force a second pipe; this cannot be overridden yet
    if(e.mode >= 2) flags &= ~(unsigned int)VEHICLE_HANDLING_MODEL_NO_EXHAUST;
    if(e.mode == 2) flags &= ~(unsigned int)VEHICLE_HANDLING_MODEL_DOUBLE_EXHAUST;
    if(e.mode == 3) flags |=  (unsigned int)VEHICLE_HANDLING_MODEL_DOUBLE_EXHAUST;
    AddExhaust(veh);
    pos = oldPos;
    pos2 = oldPos2;
    flags = oldFlags;
}

ON_MOD_LOAD()
{
    logger->SetTag("HLG");
    void* game = aml->GetLibHandle("libGTASA.so");
    if(!game) { logger->Error("libGTASA.so missing"); return; }

    std::string dir = std::string(aml->GetAndroidDataPath()) + "/HLG";
    mkdir(dir.c_str(), 0770);
    filePath = dir + "/data.ini";
    logPath = dir + "/crash.log";
    remove(logPath.c_str());
    Log("0 HLG 2.1.2 loaded");
    uiPath = dir + "/ui.ini";
    Load();
    if(FILE* f = fopen(uiPath.c_str(), "r")) { if(fscanf(f, "%f %f", &iconX, &iconY) != 2) { iconX = 0.05f; iconY = 0.4f; } fclose(f); }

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
