// HLG Handling Adjuster beta 1 - GTA SA 2.10 arm64 (AML + SAUtils)
#include <cfloat>
#include <cmath>
#include <mod/amlmod.h>
#include <mod/logger.h>
#include <aml-psdk/game_sa/entity/Vehicle.h>
#include <aml-psdk/game_sa/entity/PlayerPed.h>
#include <aml-psdk/game_sa/engine/ModelInfo.h>
#include <aml-psdk/game_sa/engine/VehicleModelInfo.h>
#include <aml-psdk/game_sa/other/HandlingData.h>
#include <isautils.h>
#include <sys/stat.h>
#include <cstdio>
#include <string>
#include <map>

MYMOD(net.hlg.handling, HLG Handling Adjuster, 0.1, HLG)

// mode: 0 game default, 1 no smoke, 2 single, 3 double. x/y/z are offsets in cm.
struct Edit { int mode = 0, x = 0, y = 0, z = 0; };
static std::map<int, Edit> edits;   // only edited cars are stored
static std::string filePath;
static ISAUtils* sautils = nullptr;
static int curModel = -1;
static int idMode, idX, idY, idZ;
static const char* modeNames[] = { "Default", "No smoke", "Single", "Double" };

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

// Point the menu at the car the player is in
static void ShowCar(int model)
{
    curModel = model;
    Edit e;
    auto it = edits.find(model);
    if(it != edits.end()) e = it->second;
    *sautils->GetSettingValuePointer(idMode) = e.mode;
    *sautils->GetSettingValuePointer(idX) = e.x + 100;
    *sautils->GetSettingValuePointer(idY) = e.y + 100;
    *sautils->GetSettingValuePointer(idZ) = e.z + 100;
}

static void OnChange(int, int value, void* data)
{
    if(curModel < 0) return;
    Edit e;
    auto it = edits.find(curModel);
    if(it != edits.end()) e = it->second;
    switch((int)(intptr_t)data)
    {
        case 0: e.mode = value; break;
        case 1: e.x = value - 100; break;
        case 2: e.y = value - 100; break;
        case 3: e.z = value - 100; break;
    }
    if(!e.mode && !e.x && !e.y && !e.z) edits.erase(curModel);
    else edits[curModel] = e;
    Save();
}

static const char* DrawCm(int value, void*)
{
    static char buf[16];
    snprintf(buf, sizeof(buf), "%+d cm", value - 100);
    return buf;
}

DECL_HOOKv(AddExhaust, CVehicle* veh)
{
    int model = veh->m_nModelIndex;
    if(veh == FindPlayerVehicle(-1, false) && model != curModel) ShowCar(model);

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
    if(e.mode >= 2) flags &= ~(unsigned int)VEHICLE_HANDLING_MODEL_NO_EXHAUST;
    if(e.mode == 2) flags &= ~(unsigned int)VEHICLE_HANDLING_MODEL_DOUBLE_EXHAUST;
    if(e.mode == 3) flags |=  (unsigned int)VEHICLE_HANDLING_MODEL_DOUBLE_EXHAUST;
    AddExhaust(veh);
    pos = oldPos;
    flags = oldFlags;
}

ON_MOD_LOAD()
{
    logger->SetTag("HLG");
    sautils = (ISAUtils*)GetInterface("SAUtils");
    void* game = aml->GetLibHandle("libGTASA.so");
    if(!sautils || !game) { logger->Error("SAUtils or libGTASA.so missing"); return; }

    std::string dir = std::string(aml->GetAndroidDataPath()) + "/HLG";
    mkdir(dir.c_str(), 0770);
    filePath = dir + "/data.ini";
    Load();

    idMode = sautils->AddClickableItem(SetType_Mods, "HLG Exhaust", 0, 0, 3, modeNames, OnChange, (void*)0);
    idX = sautils->AddSliderItem(SetType_Mods, "HLG Smoke left/right", 100, 0, 200, OnChange, DrawCm, (void*)1);
    idY = sautils->AddSliderItem(SetType_Mods, "HLG Smoke back/front", 100, 0, 200, OnChange, DrawCm, (void*)2);
    idZ = sautils->AddSliderItem(SetType_Mods, "HLG Smoke down/up", 100, 0, 200, OnChange, DrawCm, (void*)3);

    HOOK(AddExhaust, aml->GetSym(game, "_ZN8CVehicle19AddExhaustParticlesEv"));
}
