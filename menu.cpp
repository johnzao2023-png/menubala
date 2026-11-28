// language: C++, file: menu.cpp, target: Windows 10/11 x64, MSVC
// VERSAO 9 - enemyColor padrao = #00F0FE; InitAssets migra config velho que ainda
//            traz o rosa antigo (1, 0, 0.502) para o ciano, uma unica vez
//            mantem tudo do v8: toggle Dinheiro, PollInput publico com F10, saneio de
//            hotkeys, botao Sair
#define _CRT_SECURE_NO_WARNINGS
#include <Windows.h>
#include <commdlg.h>
#include <d3d11.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <string>
#include <map>
#include <mutex>
#include <atomic>
#include <future>
#include <memory>
#include <chrono>
#include "imgui.h"
#include "assets/IconsFontAwesome4.h"
#include "dexter.h"
#include "offset_updater.h"

#pragma comment(lib, "comdlg32.lib")

#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

namespace ViperCode {

    static ImTextureID g_bgTex = (ImTextureID)0;

    static ImTextureID LoadPNG(ID3D11Device* dev, const char* path) {
        int w = 0, h = 0, n = 0;
        unsigned char* data = stbi_load(path, &w, &h, &n, 4);
        if (!data) return (ImTextureID)0;
        D3D11_TEXTURE2D_DESC desc = {};
        desc.Width = w; desc.Height = h; desc.MipLevels = 1; desc.ArraySize = 1;
        desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM; desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_DEFAULT; desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA sub = {}; sub.pSysMem = data; sub.SysMemPitch = (UINT)(w * 4);
        ID3D11Texture2D* tex = nullptr;
        if (FAILED(dev->CreateTexture2D(&desc, &sub, &tex))) { stbi_image_free(data); return (ImTextureID)0; }
        D3D11_SHADER_RESOURCE_VIEW_DESC srv = {};
        srv.Format = desc.Format; srv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D; srv.Texture2D.MipLevels = 1;
        ID3D11ShaderResourceView* view = nullptr;
        dev->CreateShaderResourceView(tex, &srv, &view);
        tex->Release(); stbi_image_free(data);
        return (ImTextureID)(uintptr_t)view;
    }

    static ImVec4 Accent = ImVec4(0.55f, 0.95f, 0.10f, 1.0f);
    static ImVec4 TextCol = ImVec4(0.95f, 0.95f, 0.95f, 1.0f);
    static ImVec4 ToggleOff = ImVec4(0.22f, 0.22f, 0.22f, 1.0f);
    static bool g_open = true;
    static bool g_paused = false;
    static int  g_tab = 0;
    static int* g_bindTarget = nullptr;

    struct ESPState {
        bool enable = true, boxes = true, skeleton = true, hp = true, armor = true, name = true, distance = true, weapon = true, line = true, radar = true, item = true, money = true;
        bool espEnemies = true, espAllies = false, espItems = true, espVehicles = true, espThroughWalls = true;
        float boxThickness = 1.5f, textSize = 12, maxDistance = 500, transparency = 100;
        // ---- v9: ciano #00F0FE como padrao de inimigos ----
        ImVec4 enemyColor = ImVec4(0.0f, 240.0f / 255.0f, 254.0f / 255.0f, 1.0f);
        ImVec4 teamColor = ImVec4(0.0f, 1.0f, 0.196f, 1.0f);
    };
    struct AimbotState {
        bool enable = true, aimEnemies = true, aimAllies = false, aimVisible = true, aimThroughWalls = true, lockTarget = true, noRecoil = true, sprayControl = true, movementComp = true;
        int aimMode = 0, bodyPart = 0, activationKey = 0x02;
        float fov = 6, smooth = 5, maxDistance = 300, lockTime = 50, assistForce = 100;
    };
    struct TriggerState {
        bool enable = true, triggerEnemies = true, triggerVisible = true, triggerThroughWalls = false, onlyWithWeapon = true, onlyAimedTarget = true, activateWithKey = true;
        int triggerMode = 0, triggerKey = 0x05;
        float fireDelay = 10, fireTime = 30, fireChance = 100, activationFOV = 2.5f;
    };
    struct MiscState {
        bool bunnyHop = true, autoStrafe = true, crouchSpam = false, noFallDamage = true, fastStop = true, slideWalk = true;
        bool rapidFire = false, noRecoil = true, noSpread = true, infiniteStamina = true;
        bool fastReload = true, fastSwitch = true, removeVisualRecoil = true, perfectAccuracy = false;
        bool radarHack = true, showSpectators = true, antiAFK = true, disableFlash = true, disableSmoke = false, competitiveMode = false;
        float gameSpeed = 1;
    };
    struct VisualsState {
        bool enableChams = true, visibleChams = true, hiddenChams = true;
        ImVec4 visibleColor = ImVec4(0.2f, 0.9f, 0.2f, 1), hiddenColor = ImVec4(0.9f, 0.2f, 0.2f, 1);
        int chamsType = 0; float chamsGlow = 0.75f;
        bool outline = true, glow = true, wireframe = false, lighting = true; float outlineThickness = 2, glowIntensity = 1;
        bool removeFog = true, removeCaustics = true, noWhiteFlash = true, customSky = false;
        float ambientBrightness = 1, contrast = 1.1f, saturation = 1;
        bool showCrosshair = true; int crosshairType = 0; float crosshairSize = 5, crosshairThickness = 1.5f, crosshairGap = 2;
        ImVec4 crosshairColor = ImVec4(0.2f, 0.9f, 0.2f, 1); bool crosshairOutline = true;
    };
    struct ConfigState {
        bool menuInGame = true, startWithWindows = false, clickSound = true, notifications = true, safeMode = true;
        float interfaceScale = 1, menuTransparency = 0.9f, cornerRadius = 8; bool animations = true; int theme = 0, currentPreset = 0;
        int openMenuKey = 0x2D, pauseCheatKey = 0x75, disableAimbotKey = 0x76, disableESPKey = 0x77, disableTriggerKey = 0x78;
    };
    static ESPState e; static AimbotState a; static TriggerState t;
    static MiscState m; static VisualsState v; static ConfigState c;

    static bool Toggle(const char* label, bool* val);

    // ---------- Ponte Dexter ----------
    static void SyncDexterSettings() {
        Dexter::Settings s{};
        s.enabled = e.enable;
        s.enemies = e.espEnemies;
        s.allies = e.espAllies;
        s.boxes = e.boxes;
        s.skeleton = e.skeleton;
        s.health = e.hp;
        s.armor = e.armor;
        s.names = e.name;
        s.distance = e.distance;
        s.weapons = e.weapon;
        s.money = e.money;
        s.box_thickness = e.boxThickness;
        s.text_size = e.textSize;
        s.max_distance_m = e.maxDistance;
        s.opacity = e.transparency / 100.0f;
        s.enemy_color[0] = e.enemyColor.x; s.enemy_color[1] = e.enemyColor.y;
        s.enemy_color[2] = e.enemyColor.z; s.enemy_color[3] = e.enemyColor.w;
        s.team_color[0] = e.teamColor.x; s.team_color[1] = e.teamColor.y;
        s.team_color[2] = e.teamColor.z; s.team_color[3] = e.teamColor.w;
        s.refresh_ms = 5;
        Dexter::SetSettings(s);
    }

    static void DisabledToggle(const char* label, bool value) {
        ImGui::BeginDisabled();
        Toggle(label, &value);
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("Sem implementacao no Dexter original.");
    }

    // ---------- Atualizacao de offsets (async) ----------
    static std::atomic<bool> g_offset_update_running{ false };
    static std::shared_ptr<std::future<OffsetUpdater::Result>> g_offset_update_future;
    static std::mutex g_offset_result_mutex;
    static OffsetUpdater::Result g_offset_update_result;
    static bool g_offset_result_ready = false;

    static void PollOffsetUpdate() {
        if (!g_offset_update_running.load() || !g_offset_update_future) return;
        if (g_offset_update_future->wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        OffsetUpdater::Result result = g_offset_update_future->get();
        {
            std::lock_guard<std::mutex> lock(g_offset_result_mutex);
            g_offset_update_result = std::move(result);
            g_offset_result_ready = true;
        }
        g_offset_update_future.reset();
        g_offset_update_running.store(false);
    }

    static void StartOffsetUpdate() {
        if (g_offset_update_running.exchange(true)) return;
        {
            std::lock_guard<std::mutex> lock(g_offset_result_mutex);
            g_offset_result_ready = false;
        }
        g_offset_update_future = std::make_shared<std::future<OffsetUpdater::Result>>(
            std::async(std::launch::async, [] {
                return OffsetUpdater::UpdateAndApply("offsets.json");
                })
        );
    }

    static const char* KeyName(int k) {
        static char buf[64];
        switch (k) {
        case 0: return "Nenhuma";
        case 1: return "Mouse 1";
        case 2: return "Mouse 2";
        case 4: return "Mouse 3";
        case 5: return "Mouse 4";
        case 6: return "Mouse 5";
        }
        UINT sc = MapVirtualKeyA(k, MAPVK_VK_TO_VSC);
        LONG lp = (LONG)(sc << 16);
        if (k == VK_INSERT || k == VK_DELETE || k == VK_HOME || k == VK_END || k == VK_PRIOR || k == VK_NEXT ||
            k == VK_LEFT || k == VK_RIGHT || k == VK_UP || k == VK_DOWN) lp |= (1L << 24);
        if (GetKeyNameTextA(lp, buf, sizeof(buf)) > 0) return buf;
        snprintf(buf, sizeof(buf), "VK 0x%02X", k);
        return buf;
    }

    // ---- polling publico: o main.cpp chama todo frame, antes do PeekMessage ----
    void PollInput() {
        static bool prev[256] = {};
        bool cur[256];
        for (int vk = 0; vk < 256; vk++) cur[vk] = (GetAsyncKeyState(vk) & 0x8000) != 0;

        if (g_bindTarget) {
            int found = 0;
            const int mouse[] = { 1,2,4,5,6 };
            for (int mk : mouse) if (cur[mk] && !prev[mk]) { found = mk; break; }
            if (!found) for (int vk = 8; vk < 255; vk++) if (cur[vk] && !prev[vk]) { found = vk; break; }
            if (found) {
                if (found != VK_ESCAPE) *g_bindTarget = found;
                g_bindTarget = nullptr;
            }
        }
        else {
            auto edge = [&](int vk) { return vk && cur[vk] && !prev[vk]; };
            if (edge(c.openMenuKey))       g_open = !g_open;
            if (edge(c.pauseCheatKey))     g_paused = !g_paused;
            if (edge(c.disableAimbotKey))  a.enable = !a.enable;
            if (edge(c.disableESPKey))     e.enable = !e.enable;
            if (edge(c.disableTriggerKey)) t.enable = !t.enable;
            if (edge(0x79)) Dexter::SetDebugBones(!Dexter::DebugBones()); // F10 = calibrador de bones
        }
        memcpy(prev, cur, sizeof(prev));
    }

#define WB(k,v) fprintf(f,"%s=%d\n",k,(v)?1:0)
#define WF(k,v) fprintf(f,"%s=%g\n",k,(double)(v))
#define WI(k,v) fprintf(f,"%s=%d\n",k,(int)(v))
#define WC(k,c) fprintf(f,"%s=%g,%g,%g,%g\n",k,(c).x,(c).y,(c).z,(c).w)

    static void SaveConfig(const char* path) {
        FILE* f = fopen(path, "w"); if (!f) return;
        WB("e_enable", e.enable);WB("e_boxes", e.boxes);WB("e_skeleton", e.skeleton);WB("e_hp", e.hp);WB("e_armor", e.armor);WB("e_name", e.name);
        WB("e_distance", e.distance);WB("e_weapon", e.weapon);WB("e_money", e.money);WB("e_line", e.line);WB("e_radar", e.radar);WB("e_item", e.item);
        WB("e_espEnemies", e.espEnemies);WB("e_espAllies", e.espAllies);WB("e_espItems", e.espItems);WB("e_espVehicles", e.espVehicles);WB("e_espThroughWalls", e.espThroughWalls);
        WF("e_boxThickness", e.boxThickness);WF("e_textSize", e.textSize);WF("e_maxDistance", e.maxDistance);WF("e_transparency", e.transparency);
        WC("e_enemyColor", e.enemyColor);WC("e_teamColor", e.teamColor);
        WB("a_enable", a.enable);WB("a_aimEnemies", a.aimEnemies);WB("a_aimAllies", a.aimAllies);WB("a_aimVisible", a.aimVisible);WB("a_aimThroughWalls", a.aimThroughWalls);
        WB("a_lockTarget", a.lockTarget);WB("a_noRecoil", a.noRecoil);WB("a_sprayControl", a.sprayControl);WB("a_movementComp", a.movementComp);
        WI("a_aimMode", a.aimMode);WI("a_bodyPart", a.bodyPart);WI("a_activationKey", a.activationKey);
        WF("a_fov", a.fov);WF("a_smooth", a.smooth);WF("a_maxDistance", a.maxDistance);WF("a_lockTime", a.lockTime);WF("a_assistForce", a.assistForce);
        WB("t_enable", t.enable);WB("t_triggerEnemies", t.triggerEnemies);WB("t_triggerVisible", t.triggerVisible);WB("t_triggerThroughWalls", t.triggerThroughWalls);
        WB("t_onlyWithWeapon", t.onlyWithWeapon);WB("t_onlyAimedTarget", t.onlyAimedTarget);WB("t_activateWithKey", t.activateWithKey);
        WI("t_triggerMode", t.triggerMode);WI("t_triggerKey", t.triggerKey);
        WF("t_fireDelay", t.fireDelay);WF("t_fireTime", t.fireTime);WF("t_fireChance", t.fireChance);WF("t_activationFOV", t.activationFOV);
        WB("m_bunnyHop", m.bunnyHop);WB("m_autoStrafe", m.autoStrafe);WB("m_crouchSpam", m.crouchSpam);WB("m_noFallDamage", m.noFallDamage);WB("m_fastStop", m.fastStop);WB("m_slideWalk", m.slideWalk);
        WB("m_rapidFire", m.rapidFire);WB("m_noRecoil", m.noRecoil);WB("m_noSpread", m.noSpread);WB("m_infiniteStamina", m.infiniteStamina);
        WB("m_fastReload", m.fastReload);WB("m_fastSwitch", m.fastSwitch);WB("m_removeVisualRecoil", m.removeVisualRecoil);WB("m_perfectAccuracy", m.perfectAccuracy);
        WB("m_radarHack", m.radarHack);WB("m_showSpectators", m.showSpectators);WB("m_antiAFK", m.antiAFK);WB("m_disableFlash", m.disableFlash);WB("m_disableSmoke", m.disableSmoke);WB("m_competitiveMode", m.competitiveMode);
        WF("m_gameSpeed", m.gameSpeed);
        WB("v_enableChams", v.enableChams);WB("v_visibleChams", v.visibleChams);WB("v_hiddenChams", v.hiddenChams);
        WC("v_visibleColor", v.visibleColor);WC("v_hiddenColor", v.hiddenColor);
        WI("v_chamsType", v.chamsType);WF("v_chamsGlow", v.chamsGlow);
        WB("v_outline", v.outline);WB("v_glow", v.glow);WB("v_wireframe", v.wireframe);WB("v_lighting", v.lighting);
        WF("v_outlineThickness", v.outlineThickness);WF("v_glowIntensity", v.glowIntensity);
        WB("v_removeFog", v.removeFog);WB("v_removeCaustics", v.removeCaustics);WB("v_noWhiteFlash", v.noWhiteFlash);WB("v_customSky", v.customSky);
        WF("v_ambientBrightness", v.ambientBrightness);WF("v_contrast", v.contrast);WF("v_saturation", v.saturation);
        WB("v_showCrosshair", v.showCrosshair);WI("v_crosshairType", v.crosshairType);
        WF("v_crosshairSize", v.crosshairSize);WF("v_crosshairThickness", v.crosshairThickness);WF("v_crosshairGap", v.crosshairGap);
        WC("v_crosshairColor", v.crosshairColor);WB("v_crosshairOutline", v.crosshairOutline);
        WB("c_menuInGame", c.menuInGame);WB("c_startWithWindows", c.startWithWindows);WB("c_clickSound", c.clickSound);WB("c_notifications", c.notifications);WB("c_safeMode", c.safeMode);
        WF("c_interfaceScale", c.interfaceScale);WF("c_menuTransparency", c.menuTransparency);WF("c_cornerRadius", c.cornerRadius);
        WB("c_animations", c.animations);WI("c_theme", c.theme);WI("c_currentPreset", c.currentPreset);
        WI("c_openMenuKey", c.openMenuKey);WI("c_pauseCheatKey", c.pauseCheatKey);WI("c_disableAimbotKey", c.disableAimbotKey);WI("c_disableESPKey", c.disableESPKey);WI("c_disableTriggerKey", c.disableTriggerKey);
        fclose(f);
    }

    static bool LoadConfig(const char* path) {
        FILE* f = fopen(path, "r"); if (!f) return false;
        std::map<std::string, std::string> kv;
        char line[512];
        while (fgets(line, sizeof(line), f)) {
            char* eq = strchr(line, '=');
            if (!eq) continue;
            *eq = 0;
            std::string k = line, val = eq + 1;
            while (!val.empty() && (val.back() == '\n' || val.back() == '\r')) val.pop_back();
            kv[k] = val;
        }
        fclose(f);
        auto GB = [&](const char* k, bool d) { auto it = kv.find(k); return it == kv.end() ? d : (atoi(it->second.c_str()) != 0); };
        auto GF = [&](const char* k, float d) { auto it = kv.find(k); return it == kv.end() ? d : (float)atof(it->second.c_str()); };
        auto GI = [&](const char* k, int d) { auto it = kv.find(k); return it == kv.end() ? d : atoi(it->second.c_str()); };
        auto GC = [&](const char* k, ImVec4 d) { auto it = kv.find(k); if (it == kv.end())return d; ImVec4 r = d; sscanf(it->second.c_str(), "%f,%f,%f,%f", &r.x, &r.y, &r.z, &r.w); return r; };

        e.enable = GB("e_enable", e.enable);e.boxes = GB("e_boxes", e.boxes);e.skeleton = GB("e_skeleton", e.skeleton);e.hp = GB("e_hp", e.hp);e.armor = GB("e_armor", e.armor);e.name = GB("e_name", e.name);
        e.distance = GB("e_distance", e.distance);e.weapon = GB("e_weapon", e.weapon);e.money = GB("e_money", e.money);e.line = GB("e_line", e.line);e.radar = GB("e_radar", e.radar);e.item = GB("e_item", e.item);
        e.espEnemies = GB("e_espEnemies", e.espEnemies);e.espAllies = GB("e_espAllies", e.espAllies);e.espItems = GB("e_espItems", e.espItems);e.espVehicles = GB("e_espVehicles", e.espVehicles);e.espThroughWalls = GB("e_espThroughWalls", e.espThroughWalls);
        e.boxThickness = GF("e_boxThickness", e.boxThickness);e.textSize = GF("e_textSize", e.textSize);e.maxDistance = GF("e_maxDistance", e.maxDistance);e.transparency = GF("e_transparency", e.transparency);
        e.enemyColor = GC("e_enemyColor", e.enemyColor);e.teamColor = GC("e_teamColor", e.teamColor);
        a.enable = GB("a_enable", a.enable);a.aimEnemies = GB("a_aimEnemies", a.aimEnemies);a.aimAllies = GB("a_aimAllies", a.aimAllies);a.aimVisible = GB("a_aimVisible", a.aimVisible);a.aimThroughWalls = GB("a_aimThroughWalls", a.aimThroughWalls);
        a.lockTarget = GB("a_lockTarget", a.lockTarget);a.noRecoil = GB("a_noRecoil", a.noRecoil);a.sprayControl = GB("a_sprayControl", a.sprayControl);a.movementComp = GB("a_movementComp", a.movementComp);
        a.aimMode = GI("a_aimMode", a.aimMode);a.bodyPart = GI("a_bodyPart", a.bodyPart);a.activationKey = GI("a_activationKey", a.activationKey);
        a.fov = GF("a_fov", a.fov);a.smooth = GF("a_smooth", a.smooth);a.maxDistance = GF("a_maxDistance", a.maxDistance);a.lockTime = GF("a_lockTime", a.lockTime);a.assistForce = GF("a_assistForce", a.assistForce);
        t.enable = GB("t_enable", t.enable);t.triggerEnemies = GB("t_triggerEnemies", t.triggerEnemies);t.triggerVisible = GB("t_triggerVisible", t.triggerVisible);t.triggerThroughWalls = GB("t_triggerThroughWalls", t.triggerThroughWalls);
        t.onlyWithWeapon = GB("t_onlyWithWeapon", t.onlyWithWeapon);t.onlyAimedTarget = GB("t_onlyAimedTarget", t.onlyAimedTarget);t.activateWithKey = GB("t_activateWithKey", t.activateWithKey);
        t.triggerMode = GI("t_triggerMode", t.triggerMode);t.triggerKey = GI("t_triggerKey", t.triggerKey);
        t.fireDelay = GF("t_fireDelay", t.fireDelay);t.fireTime = GF("t_fireTime", t.fireTime);t.fireChance = GF("t_fireChance", t.fireChance);t.activationFOV = GF("t_activationFOV", t.activationFOV);
        m.bunnyHop = GB("m_bunnyHop", m.bunnyHop);m.autoStrafe = GB("m_autoStrafe", m.autoStrafe);m.crouchSpam = GB("m_crouchSpam", m.crouchSpam);m.noFallDamage = GB("m_noFallDamage", m.noFallDamage);m.fastStop = GB("m_fastStop", m.fastStop);m.slideWalk = GB("m_slideWalk", m.slideWalk);
        m.rapidFire = GB("m_rapidFire", m.rapidFire);m.noRecoil = GB("m_noRecoil", m.noRecoil);m.noSpread = GB("m_noSpread", m.noSpread);m.infiniteStamina = GB("m_infiniteStamina", m.infiniteStamina);
        m.fastReload = GB("m_fastReload", m.fastReload);m.fastSwitch = GB("m_fastSwitch", m.fastSwitch);m.removeVisualRecoil = GB("m_removeVisualRecoil", m.removeVisualRecoil);m.perfectAccuracy = GB("m_perfectAccuracy", m.perfectAccuracy);
        m.radarHack = GB("m_radarHack", m.radarHack);m.showSpectators = GB("m_showSpectators", m.showSpectators);m.antiAFK = GB("m_antiAFK", m.antiAFK);m.disableFlash = GB("m_disableFlash", m.disableFlash);m.disableSmoke = GB("m_disableSmoke", m.disableSmoke);m.competitiveMode = GB("m_competitiveMode", m.competitiveMode);
        m.gameSpeed = GF("m_gameSpeed", m.gameSpeed);
        v.enableChams = GB("v_enableChams", v.enableChams);v.visibleChams = GB("v_visibleChams", v.visibleChams);v.hiddenChams = GB("v_hiddenChams", v.hiddenChams);
        v.visibleColor = GC("v_visibleColor", v.visibleColor);v.hiddenColor = GC("v_hiddenColor", v.hiddenColor);
        v.chamsType = GI("v_chamsType", v.chamsType);v.chamsGlow = GF("v_chamsGlow", v.chamsGlow);
        v.outline = GB("v_outline", v.outline);v.glow = GB("v_glow", v.glow);v.wireframe = GB("v_wireframe", v.wireframe);v.lighting = GB("v_lighting", v.lighting);
        v.outlineThickness = GF("v_outlineThickness", v.outlineThickness);v.glowIntensity = GF("v_glowIntensity", v.glowIntensity);
        v.removeFog = GB("v_removeFog", v.removeFog);v.removeCaustics = GB("v_removeCaustics", v.removeCaustics);v.noWhiteFlash = GB("v_noWhiteFlash", v.noWhiteFlash);v.customSky = GB("v_customSky", v.customSky);
        v.ambientBrightness = GF("v_ambientBrightness", v.ambientBrightness);v.contrast = GF("v_contrast", v.contrast);v.saturation = GF("v_saturation", v.saturation);
        v.showCrosshair = GB("v_showCrosshair", v.showCrosshair);v.crosshairType = GI("v_crosshairType", v.crosshairType);
        v.crosshairSize = GF("v_crosshairSize", v.crosshairSize);v.crosshairThickness = GF("v_crosshairThickness", v.crosshairThickness);v.crosshairGap = GF("v_crosshairGap", v.crosshairGap);
        v.crosshairColor = GC("v_crosshairColor", v.crosshairColor);v.crosshairOutline = GB("v_crosshairOutline", v.crosshairOutline);
        c.menuInGame = GB("c_menuInGame", c.menuInGame);c.startWithWindows = GB("c_startWithWindows", c.startWithWindows);c.clickSound = GB("c_clickSound", c.clickSound);c.notifications = GB("c_notifications", c.notifications);c.safeMode = GB("c_safeMode", c.safeMode);
        c.interfaceScale = GF("c_interfaceScale", c.interfaceScale);c.menuTransparency = GF("c_menuTransparency", c.menuTransparency);c.cornerRadius = GF("c_cornerRadius", c.cornerRadius);
        c.animations = GB("c_animations", c.animations);c.theme = GI("c_theme", c.theme);c.currentPreset = GI("c_currentPreset", c.currentPreset);
        c.openMenuKey = GI("c_openMenuKey", c.openMenuKey);c.pauseCheatKey = GI("c_pauseCheatKey", c.pauseCheatKey);c.disableAimbotKey = GI("c_disableAimbotKey", c.disableAimbotKey);c.disableESPKey = GI("c_disableESPKey", c.disableESPKey);c.disableTriggerKey = GI("c_disableTriggerKey", c.disableTriggerKey);
        return true;
    }

    static void PresetPath(char* out, int n) { snprintf(out, 128, "config/preset_%d.cfg", n); }

    static void ImportDialog() {
        char file[MAX_PATH] = "";
        OPENFILENAMEA ofn = {}; ofn.lStructSize = sizeof(ofn);
        ofn.lpstrFilter = "Viper Config (*.cfg)\0*.cfg\0Todos os arquivos\0*.*\0";
        ofn.lpstrFile = file; ofn.nMaxFile = MAX_PATH;
        ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
        if (GetOpenFileNameA(&ofn)) { LoadConfig(file); SyncDexterSettings(); }
    }
    static void ExportDialog() {
        char file[MAX_PATH] = "viper.cfg";
        OPENFILENAMEA ofn = {}; ofn.lStructSize = sizeof(ofn);
        ofn.lpstrFilter = "Viper Config (*.cfg)\0*.cfg\0Todos os arquivos\0*.*\0";
        ofn.lpstrFile = file; ofn.nMaxFile = MAX_PATH;
        ofn.Flags = OFN_OVERWRITEPROMPT;
        if (GetSaveFileNameA(&ofn)) SaveConfig(file);
    }

    void InitAssets(ID3D11Device* device) {
        g_bgTex = LoadPNG(device, "assets/background.png");
        CreateDirectoryA("config", nullptr);
        LoadConfig("config/viper.cfg");
        // ---- v9: config velho que ainda traz o rosa antigo vira o ciano padrao ----
        if (e.enemyColor.x > 0.99f && e.enemyColor.y < 0.01f &&
            e.enemyColor.z > 0.49f && e.enemyColor.z < 0.51f) {
            e.enemyColor = ImVec4(0.0f, 240.0f / 255.0f, 254.0f / 255.0f, 1.0f);
        }
        if (!c.openMenuKey)       c.openMenuKey = 0x2D; // INSERT
        if (!c.pauseCheatKey)     c.pauseCheatKey = 0x75;
        if (!c.disableAimbotKey)  c.disableAimbotKey = 0x76;
        if (!c.disableESPKey)     c.disableESPKey = 0x77;
        if (!c.disableTriggerKey) c.disableTriggerKey = 0x78;
        SyncDexterSettings();
    }

    // ---------- Widgets ----------
    static bool Toggle(const char* label, bool* val) {
        ImGui::PushID(label);
        ImVec2 pos = ImGui::GetCursorScreenPos();
        const float sw = 42, sh = 20;
        float H = ImGui::GetFrameHeight();
        ImVec2 txt = ImGui::CalcTextSize(label);
        ImGui::InvisibleButton("##tg", ImVec2(sw + 8 + txt.x, H));
        bool clicked = ImGui::IsItemClicked();
        if (clicked) *val = !*val;
        bool hov = ImGui::IsItemHovered();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        float oy = pos.y + (H - sh) * 0.5f;
        ImVec4 bg = *val ? Accent : ToggleOff;
        if (hov) bg = ImVec4(bg.x * 1.15f, bg.y * 1.15f, bg.z * 1.15f, 1);
        dl->AddRectFilled(ImVec2(pos.x, oy), ImVec2(pos.x + sw, oy + sh), ImGui::ColorConvertFloat4ToU32(bg), sh * 0.5f);
        float kx = *val ? pos.x + sw - sh + 2 : pos.x + 2;
        dl->AddCircleFilled(ImVec2(kx + sh * 0.5f - 2, oy + sh * 0.5f), sh * 0.5f - 3, IM_COL32(255, 255, 255, 255));
        dl->AddText(ImVec2(pos.x + sw + 8, oy + (sh - txt.y) * 0.5f), ImGui::ColorConvertFloat4ToU32(TextCol), label);
        ImGui::PopID();
        return clicked;
    }

    static void Slider(const char* label, float* val, float mn, float mx, const char* fmt = "%.1f") {
        ImGui::PushID(label);
        if (ImGui::BeginTable("row", 3, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_NoSavedSettings, ImVec2(0, 0))) {
            ImGui::TableSetupColumn("l", ImGuiTableColumnFlags_WidthFixed, 140);
            ImGui::TableSetupColumn("s", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("v", ImGuiTableColumnFlags_WidthFixed, 58);
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted(label);
            ImGui::TableNextColumn();
            float w = ImGui::GetContentRegionAvail().x; if (w < 40) w = 40;
            float H = ImGui::GetFrameHeight();
            ImVec2 p = ImGui::GetCursorScreenPos();
            float cy = p.y + H * 0.5f;
            ImDrawList* dl = ImGui::GetWindowDrawList();
            float t = (*val - mn) / (mx - mn); if (t < 0) t = 0; if (t > 1) t = 1;
            dl->AddRectFilled(ImVec2(p.x, cy - 2), ImVec2(p.x + w, cy + 2), IM_COL32(50, 50, 50, 255), 2.0f);
            dl->AddRectFilled(ImVec2(p.x, cy - 2), ImVec2(p.x + w * t, cy + 2), ImGui::ColorConvertFloat4ToU32(Accent), 2.0f);
            ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 10.0f);
            ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0, 0, 0, 0));
            ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, ImVec4(0, 0, 0, 0));
            ImGui::PushStyleColor(ImGuiCol_FrameBgActive, ImVec4(0, 0, 0, 0));
            ImGui::SetNextItemWidth(w);
            ImGui::SliderFloat("##s", val, mn, mx, "");
            ImGui::PopStyleColor(3); ImGui::PopStyleVar();
            ImGui::TableNextColumn();
            ImVec2 bp = ImGui::GetCursorScreenPos();
            float bh = ImGui::GetFrameHeight();
            const float bw = 58.0f;
            ImGui::Dummy(ImVec2(bw, bh));
            dl->AddRectFilled(bp, ImVec2(bp.x + bw, bp.y + bh), IM_COL32(20, 22, 16, 255), 4.0f);
            dl->AddRect(bp, ImVec2(bp.x + bw, bp.y + bh), ImGui::ColorConvertFloat4ToU32(ImVec4(0.55f, 0.95f, 0.10f, 0.7f)), 4.0f, ImDrawFlags_None, 1.0f);
            char vb[64]; snprintf(vb, sizeof(vb), fmt, *val);
            ImVec2 ts = ImGui::CalcTextSize(vb);
            dl->AddText(ImVec2(bp.x + (bw - ts.x) * 0.5f, bp.y + (bh - ts.y) * 0.5f), ImGui::ColorConvertFloat4ToU32(TextCol), vb);
            ImGui::EndTable();
        }
        ImGui::PopID();
    }

    static void ComboRow(const char* label, int* cur, const char* items) {
        ImGui::PushID(label);
        if (ImGui::BeginTable("row", 2, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_NoSavedSettings, ImVec2(0, 0))) {
            ImGui::TableSetupColumn("l", ImGuiTableColumnFlags_WidthFixed, 140);
            ImGui::TableSetupColumn("c", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted(label);
            ImGui::TableNextColumn();
            ImGui::SetNextItemWidth(-1);
            ImGui::Combo("##c", cur, items);
            ImGui::EndTable();
        }
        ImGui::PopID();
    }

    static void ColorRow(const char* label, ImVec4* col) {
        ImGui::PushID(label);
        if (ImGui::BeginTable("row", 2, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_NoSavedSettings, ImVec2(0, 0))) {
            ImGui::TableSetupColumn("l", ImGuiTableColumnFlags_WidthFixed, 140);
            ImGui::TableSetupColumn("c", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted(label);
            ImGui::TableNextColumn();
            ImGui::ColorEdit4("##c", (float*)col, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel);
            ImGui::EndTable();
        }
        ImGui::PopID();
    }

    static void KeyBindRow(const char* label, int* code) {
        ImGui::PushID(label);
        if (ImGui::BeginTable("row", 2, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_NoSavedSettings, ImVec2(0, 0))) {
            ImGui::TableSetupColumn("l", ImGuiTableColumnFlags_WidthFixed, 140);
            ImGui::TableSetupColumn("c", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted(label);
            ImGui::TableNextColumn();
            bool listening = (g_bindTarget == code);
            if (listening) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.5f, 0.8f, 0.1f, 0.9f));
            char lbl[96]; snprintf(lbl, sizeof(lbl), "%s", listening ? "..." : KeyName(*code));
            if (ImGui::Button(lbl, ImVec2(-1, 0))) g_bindTarget = code;
            if (listening) ImGui::PopStyleColor();
            ImGui::EndTable();
        }
        ImGui::PopID();
    }

    static void SectionTitle(const char* s) {
        ImGui::TextColored(Accent, "%s", s);
        ImGui::Separator(); ImGui::Spacing();
    }

#define ROW2(L, R) do { ImGui::TableNextRow(); ImGui::TableNextColumn(); L; ImGui::TableNextColumn(); R; } while(0)
#define EMPTY (void)0

    static void PresetButtons() {
        char pp[128]; PresetPath(pp, c.currentPreset);
        if (ImGui::Button("+ Salvar")) { SaveConfig(pp); SaveConfig("config/viper.cfg"); }
        ImGui::SameLine();
        if (ImGui::Button("Carregar")) { LoadConfig(pp); SyncDexterSettings(); }
        ImGui::SameLine();
        if (ImGui::Button("Excluir")) { remove(pp); }
    }
    static void ImportButtons() {
        if (ImGui::Button("Importar Config")) { ImportDialog(); }
        ImGui::SameLine();
        if (ImGui::Button("Exportar Config")) ExportDialog();
    }

    static void RenderOffsetUpdateControls() {
        SectionTitle("Offsets do CS2");

        const bool running = g_offset_update_running.load();
        if (running) ImGui::BeginDisabled();

        if (ImGui::Button(
            running ? "Baixando offsets..." : ICON_FA_DOWNLOAD " Atualizar offsets automaticamente",
            ImVec2(-1.0f, 34.0f))) {
            StartOffsetUpdate();
        }

        if (running) ImGui::EndDisabled();

        const Dexter::Offsets offsets = Dexter::CurrentOffsets();
        const int game_build = Dexter::GameBuildNumber();

        ImGui::Text("Dump carregado: %d", offsets.build_number);
        ImGui::Text("Build do CS2:   %d", game_build);

        if (game_build && offsets.build_number != game_build)
            ImGui::TextColored(ImVec4(1.0f, 0.65f, 0.1f, 1.0f), "Build diferente. Clique em atualizar.");
        else if (game_build)
            ImGui::TextColored(Accent, "Offsets correspondem ao build aberto.");

        ImGui::TextWrapped("Dexter: %s", Dexter::Status().c_str());

        std::lock_guard<std::mutex> lock(g_offset_result_mutex);
        if (g_offset_result_ready) {
            ImGui::TextColored(
                g_offset_update_result.success ? Accent : ImVec4(1.0f, 0.25f, 0.2f, 1.0f),
                "%s", g_offset_update_result.message.c_str());
        }
    }

    // ---------- Abas ----------
    static void TabESP() {
        if (ImGui::BeginTable("esp", 2, ImGuiTableFlags_SizingFixedFit, ImVec2(0, 0))) {
            ImGui::TableSetupColumn("a", ImGuiTableColumnFlags_WidthFixed, 300);
            ImGui::TableSetupColumn("b", ImGuiTableColumnFlags_WidthStretch);
            ROW2(EMPTY, SectionTitle("Configuracoes de ESP"));
            ROW2(Toggle("Enable ESP", &e.enable), Toggle("ESP em Inimigos", &e.espEnemies));
            ROW2(Toggle("Boxes (Caixas)", &e.boxes), Toggle("ESP em Aliados", &e.espAllies));
            ROW2(Toggle("Esqueleto", &e.skeleton), DisabledToggle("ESP em Itens", e.espItems));
            ROW2(Toggle("Vida (HP)", &e.hp), DisabledToggle("ESP em Veiculos", e.espVehicles));
            ROW2(Toggle("Armadura (Colete)", &e.armor), DisabledToggle("ESP Atraves de Paredes", e.espThroughWalls));
            ROW2(Toggle("Nome", &e.name), SectionTitle("Ajustes Visuais"));
            ROW2(Toggle("Distancia", &e.distance), Slider("Espessura da Caixa", &e.boxThickness, 0.5f, 5));
            ROW2(Toggle("Arma", &e.weapon), Slider("Tamanho do Texto", &e.textSize, 8, 24, "%.0f"));
            ROW2(Toggle("Dinheiro", &e.money), EMPTY);
            ROW2(DisabledToggle("Linha (para o alvo)", e.line), Slider("Distancia Maxima (m)", &e.maxDistance, 50, 1000, "%.0f"));
            ROW2(DisabledToggle("Radar (Mini ESP)", e.radar), Slider("Transparencia", &e.transparency, 0, 100, "%.0f"));
            ROW2(DisabledToggle("Item (Loot)", e.item), SectionTitle("Cores do ESP"));
            ROW2(EMPTY, ColorRow("Cor Inimigos", &e.enemyColor));
            ROW2(EMPTY, ColorRow("Cor Aliados", &e.teamColor));
            ImGui::EndTable();
        }
        SyncDexterSettings();
    }

    static void TabAimbot() {
        if (ImGui::BeginTable("aim", 2, ImGuiTableFlags_SizingFixedFit, ImVec2(0, 0))) {
            ImGui::TableSetupColumn("a", ImGuiTableColumnFlags_WidthFixed, 300);
            ImGui::TableSetupColumn("b", ImGuiTableColumnFlags_WidthStretch);
            ROW2(EMPTY, SectionTitle("Modo de Mira"));
            ROW2(Toggle("Enable Aimbot", &a.enable), ComboRow("Modo de Aimbot", &a.aimMode, "Automatico\0Manual\0"));
            ROW2(Toggle("Mirar em Inimigos", &a.aimEnemies), ComboRow("Parte do Corpo", &a.bodyPart, "Cabeca\0Peito\0Corpo\0"));
            ROW2(Toggle("Mirar em Aliados", &a.aimAllies), KeyBindRow("Tecla de Ativacao", &a.activationKey));
            ROW2(Toggle("Mirar em Visiveis", &a.aimVisible), EMPTY);
            ROW2(Toggle("Mirar Atraves de Paredes", &a.aimThroughWalls), SectionTitle("Ajustes do Aimbot"));
            ROW2(Toggle("Travar no Alvo", &a.lockTarget), Slider("FOV (Campo de Mira)", &a.fov, 1, 30));
            ROW2(Toggle("Recuo (No Recoil)", &a.noRecoil), Slider("Suavidade (Smooth)", &a.smooth, 1, 20));
            ROW2(Toggle("Controle de Spray", &a.sprayControl), Slider("Distancia Maxima (m)", &a.maxDistance, 50, 1000, "%.0f"));
            ROW2(Toggle("Compensacao de Movimento", &a.movementComp), Slider("Tempo de Travamento (ms)", &a.lockTime, 10, 200, "%.0f"));
            ROW2(EMPTY, Slider("Forca da Assistencia", &a.assistForce, 0, 100, "%.0f"));
            ImGui::EndTable();
        }
    }

    static void TabTrigger() {
        if (ImGui::BeginTable("trg", 2, ImGuiTableFlags_SizingFixedFit, ImVec2(0, 0))) {
            ImGui::TableSetupColumn("a", ImGuiTableColumnFlags_WidthFixed, 300);
            ImGui::TableSetupColumn("b", ImGuiTableColumnFlags_WidthStretch);
            ROW2(EMPTY, SectionTitle("Modo de Disparo"));
            ROW2(Toggle("Enable Triggerbot", &t.enable), ComboRow("Modo do Trigger", &t.triggerMode, "Normal\0Rapido\0"));
            ROW2(Toggle("Disparar em Inimigos", &t.triggerEnemies), KeyBindRow("Tecla do Trigger", &t.triggerKey));
            ROW2(Toggle("Disparar em Visiveis", &t.triggerVisible), EMPTY);
            ROW2(Toggle("Disparar Atraves de Paredes", &t.triggerThroughWalls), SectionTitle("Ajustes do Trigger"));
            ROW2(Toggle("Apenas com Arma", &t.onlyWithWeapon), Slider("Delay de Disparo (ms)", &t.fireDelay, 0, 100, "%.0f"));
            ROW2(Toggle("Apenas em Alvo Mirado", &t.onlyAimedTarget), Slider("Tempo de Disparo (ms)", &t.fireTime, 10, 200, "%.0f"));
            ROW2(Toggle("Ativar com Tecla", &t.activateWithKey), Slider("Chance de Disparo (%)", &t.fireChance, 0, 100, "%.0f"));
            ROW2(EMPTY, Slider("Campo de Ativacao (FOV)", &t.activationFOV, 0.5f, 10));
            ImGui::EndTable();
        }
    }

    static void TabMisc() {
        if (ImGui::BeginTable("misc", 2, ImGuiTableFlags_SizingFixedFit, ImVec2(0, 0))) {
            ImGui::TableSetupColumn("a", ImGuiTableColumnFlags_WidthFixed, 330);
            ImGui::TableSetupColumn("b", ImGuiTableColumnFlags_WidthStretch);
            ROW2(SectionTitle("Movimento"), SectionTitle("Armas"));
            ROW2(Toggle("Bunny Hop (Auto Jump)", &m.bunnyHop), Toggle("Recarregamento Rapido", &m.fastReload));
            ROW2(Toggle("Auto Strafe", &m.autoStrafe), Toggle("Troca Rapida de Arma", &m.fastSwitch));
            ROW2(Toggle("Crouch Spammer", &m.crouchSpam), Toggle("Remover Recuo Visual", &m.removeVisualRecoil));
            ROW2(Toggle("No Fall Damage", &m.noFallDamage), Toggle("Precisao Perfeita", &m.perfectAccuracy));
            ROW2(Toggle("Fast Stop", &m.fastStop), EMPTY);
            ROW2(Toggle("Slide Walk", &m.slideWalk), EMPTY);
            ROW2(SectionTitle("Exploits"), SectionTitle("Utilitarios"));
            ROW2(Toggle("Rapid Fire", &m.rapidFire), Toggle("Radar Hack (Mini Radar)", &m.radarHack));
            ROW2(Toggle("No Recoil", &m.noRecoil), Toggle("Exibir Espectadores", &m.showSpectators));
            ROW2(Toggle("No Spread", &m.noSpread), Toggle("Anti-AFK", &m.antiAFK));
            ROW2(Toggle("Infinite Stamina", &m.infiniteStamina), Toggle("Desativar Flash", &m.disableFlash));
            ROW2(EMPTY, Toggle("Desativar Smoke", &m.disableSmoke));
            ROW2(EMPTY, Toggle("Modo Competitivo", &m.competitiveMode));
            ROW2(EMPTY, SectionTitle("Outros"));
            ROW2(EMPTY, Slider("Velocidade do Jogo", &m.gameSpeed, 0.1f, 3, "%.2f"));
            ImGui::EndTable();
        }
    }

    static void TabVisuals() {
        if (ImGui::BeginTable("vis", 2, ImGuiTableFlags_SizingFixedFit, ImVec2(0, 0))) {
            ImGui::TableSetupColumn("a", ImGuiTableColumnFlags_WidthFixed, 330);
            ImGui::TableSetupColumn("b", ImGuiTableColumnFlags_WidthStretch);
            ROW2(SectionTitle("Chams (Modelos)"), SectionTitle("Destaques"));
            ROW2(Toggle("Enable Chams", &v.enableChams), Toggle("Outline (Contorno)", &v.outline));
            ROW2(Toggle("Visivel (Aliados/Inimigos)", &v.visibleChams), Toggle("Glow (Brilho)", &v.glow));
            ROW2(Toggle("Oculto (Atras da Parede)", &v.hiddenChams), Toggle("Wireframe (Aramado)", &v.wireframe));
            ROW2(ColorRow("Cor Visivel", &v.visibleColor), Toggle("Iluminacao", &v.lighting));
            ROW2(ColorRow("Cor Oculto", &v.hiddenColor), Slider("Espessura do Contorno", &v.outlineThickness, 0.5f, 5));
            ROW2(ComboRow("Tipo de Chams", &v.chamsType, "Solido\0Texturizado\0Metalico\0"), Slider("Intensidade do Glow", &v.glowIntensity, 0, 3, "%.2f"));
            ROW2(Slider("Brilho (Glow)", &v.chamsGlow, 0, 2, "%.2f"), EMPTY);
            ROW2(SectionTitle("Mundo / Ambiente"), SectionTitle("Crosshair (Mira)"));
            ROW2(Toggle("Remover Nevoa (Fog)", &v.removeFog), Toggle("Exibir Crosshair", &v.showCrosshair));
            ROW2(Toggle("Remover Efeitos de Caustica", &v.removeCaustics), ComboRow("Tipo", &v.crosshairType, "Cruz\0Ponto\0Circulo\0"));
            ROW2(Toggle("Sem Flash Branco", &v.noWhiteFlash), Slider("Tamanho", &v.crosshairSize, 1, 20));
            ROW2(Toggle("Ceu Personalizado", &v.customSky), Slider("Espessura", &v.crosshairThickness, 0.5f, 5));
            ROW2(Slider("Brilho do Ambiente", &v.ambientBrightness, 0, 3, "%.2f"), Slider("Gap (Centro)", &v.crosshairGap, 0, 10));
            ROW2(Slider("Contraste", &v.contrast, 0.5f, 2, "%.2f"), ColorRow("Cor", &v.crosshairColor));
            ROW2(Slider("Saturacao", &v.saturation, 0, 2, "%.2f"), Toggle("Contorno", &v.crosshairOutline));
            ImGui::EndTable();
        }
    }

    static void TabConfig() {
        if (ImGui::BeginTable("cfg", 2, ImGuiTableFlags_SizingFixedFit, ImVec2(0, 0))) {
            ImGui::TableSetupColumn("a", ImGuiTableColumnFlags_WidthFixed, 330);
            ImGui::TableSetupColumn("b", ImGuiTableColumnFlags_WidthStretch);
            ROW2(SectionTitle("Geral"), SectionTitle("Interface"));
            ROW2(Toggle("Menu em Jogo (Insert)", &c.menuInGame), Slider("Escala da Interface", &c.interfaceScale, 0.5f, 2, "%.2f"));
            ROW2(Toggle("Iniciar com o Windows", &c.startWithWindows), Slider("Transparencia do Menu", &c.menuTransparency, 0.3f, 1, "%.2f"));
            ROW2(Toggle("Som de Cliques", &c.clickSound), Slider("Arredondamento (Radius)", &c.cornerRadius, 0, 20));
            ROW2(Toggle("Notificacoes (Toast)", &c.notifications), Toggle("Animacoes", &c.animations));
            ROW2(Toggle("Modo Seguro (Anti-Deteccao)", &c.safeMode), ComboRow("Tema (Cores)", &c.theme, "Viper (Padrao)\0Dark\0Light\0"));
            ROW2(if (ImGui::Button("Resetar Configuracoes")) { e = ESPState();a = AimbotState();t = TriggerState();m = MiscState();v = VisualsState();c = ConfigState(); SyncDexterSettings(); }, EMPTY);
            ROW2(SectionTitle("Perfis (Presets)"), SectionTitle("Teclas (Hotkeys)"));
            ROW2(ImGui::SetNextItemWidth(-1); ImGui::Combo("##pr", &c.currentPreset, "Perfil Padrao\0Perfil Agressivo\0Perfil Furtivo\0");, KeyBindRow("Abrir / Fechar Menu", &c.openMenuKey));
            ROW2(PresetButtons(), KeyBindRow("Pausar Cheat", &c.pauseCheatKey));
            ROW2(EMPTY, KeyBindRow("Desativar Aimbot", &c.disableAimbotKey));
            ROW2(EMPTY, KeyBindRow("Desativar ESP", &c.disableESPKey));
            ROW2(EMPTY, KeyBindRow("Desativar Trigger", &c.disableTriggerKey));
            ROW2(SectionTitle("Importar / Exportar"), SectionTitle("Informacoes"));
            ROW2(ImportButtons(), ImGui::TextColored(Accent, "Viper Code v1.0"));
            ROW2(EMPTY, ImGui::Text("</> Desenvolvido por DEV JOHN"));
            ROW2(EMPTY, if (ImGui::Button("Sair do ViperCode", ImVec2(-1, 30))) {
                SaveConfig("config/viper.cfg");
                PostQuitMessage(0); // encerra o loop do main.cpp e libera o exe para o linker
            });
            ROW2(EMPTY, RenderOffsetUpdateControls());
            ImGui::EndTable();
        }
    }

    // ---------- Render (polling vive no main.cpp, nao aqui) ----------
    void Render() {
        PollOffsetUpdate();
        SyncDexterSettings();

        if (!g_open) return;

        if (!Dexter::IsAttached()) {
            ImGuiIO& io = ImGui::GetIO();
            ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f),
                ImGuiCond_Always, ImVec2(0.5f, 0.5f));
            ImGui::SetNextWindowSize(ImVec2(560, 260));
            ImGui::Begin("##aviso_jogo", nullptr,
                ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                ImGuiWindowFlags_NoCollapse);
            ImGui::Spacing();
            ImGui::TextColored(ImVec4(1.0f, 0.65f, 0.1f, 1.0f),
                ICON_FA_EXCLAMATION_TRIANGLE "  CS2 nao detectado");
            ImGui::Spacing(); ImGui::Separator(); ImGui::Spacing();
            ImGui::TextWrapped("O menu so libera as abas com o Counter-Strike 2 rodando.");
            ImGui::TextWrapped("Assim que o jogo for detectado o ESP ativa e o beep confirma.");
            ImGui::Spacing();
            ImGui::TextColored(TextCol, "Status: %s", Dexter::Status().c_str());
            ImGui::End();
            return;
        }

        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);

        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        ImGuiWindowFlags fl = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse |
            ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoScrollbar |
            ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus;
        ImGui::Begin("ViperCode", &g_open, fl);

        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 wp = ImGui::GetWindowPos();
        ImVec2 ws = ImGui::GetWindowSize();

        if (g_bgTex) dl->AddImage(g_bgTex, wp, ImVec2(wp.x + ws.x, wp.y + ws.y));
        else dl->AddRectFilled(wp, ImVec2(wp.x + ws.x, wp.y + ws.y), IM_COL32(8, 10, 6, 255), 10.0f);

        ImGui::SetCursorPos(ImVec2(20, 160));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(6, 6));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 8));
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.02f, 0.03f, 0.02f, 0.55f));
        ImGui::BeginChild("sidebar", ImVec2(180, ws.y - 250), false, ImGuiWindowFlags_NoScrollbar);
        const char* tabs[] = { "ESP", "Aimbot", "Trigger", "Misc", "Visuals", "Config" };
        const char* ico[] = { ICON_FA_EYE, ICON_FA_CROSSHAIRS, ICON_FA_PENCIL, ICON_FA_COGS, ICON_FA_PAINT_BRUSH, ICON_FA_SLIDERS };
        for (int i = 0; i < 6; i++) {
            const bool implemented = (i == 0 || i == 5);
            const bool act = (g_tab == i);

            if (!implemented) ImGui::BeginDisabled();

            ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 6.0f);
            ImGui::PushStyleColor(ImGuiCol_Button, act ? ImVec4(0.35f, 0.70f, 0.06f, 0.95f) : ImVec4(0.04f, 0.05f, 0.03f, 0.55f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.30f, 0.60f, 0.05f, 0.8f));
            ImGui::PushStyleColor(ImGuiCol_Text, act ? ImVec4(0.9f, 1.0f, 0.6f, 1) : TextCol);
            char lbl[64]; snprintf(lbl, sizeof(lbl), "  %s  %s", ico[i], tabs[i]);
            ImGui::Button(lbl, ImVec2(168, 44));
            ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
            if (act) {
                dl->AddRect(ImVec2(mn.x - 2, mn.y - 2), ImVec2(mx.x + 2, mx.y + 2), ImGui::ColorConvertFloat4ToU32(ImVec4(0.55f, 0.95f, 0.1f, 0.5f)), 8.0f, ImDrawFlags_None, 2.0f);
                dl->AddRectFilled(ImVec2(mn.x, mn.y + 4), ImVec2(mn.x + 4, mx.y - 4), ImGui::ColorConvertFloat4ToU32(Accent), 2.0f);
            }
            if (implemented && ImGui::IsItemClicked()) g_tab = i;
            if (!implemented && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                ImGui::SetTooltip("Esta aba nao possui backend no Dexter original.");
            ImGui::PopStyleColor(3); ImGui::PopStyleVar();

            if (!implemented) ImGui::EndDisabled();
        }
        ImGui::EndChild();
        ImGui::PopStyleColor(); ImGui::PopStyleVar(2);

        ImGui::SetCursorPos(ImVec2(212, 160));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(16, 14));
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.03f, 0.04f, 0.02f, 0.60f));
        ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.55f, 0.95f, 0.10f, 0.8f));
        ImGui::BeginChild("content", ImVec2(ws.x - 212 - 340, ws.y - 250), true);
        ImGui::TextColored(Accent, "%s", tabs[g_tab]);
        ImGui::Separator(); ImGui::Spacing();
        switch (g_tab) {
        case 0: TabESP(); break;
        case 1: TabAimbot(); break;
        case 2: TabTrigger(); break;
        case 3: TabMisc(); break;
        case 4: TabVisuals(); break;
        case 5: TabConfig(); break;
        }
        ImGui::EndChild();
        ImGui::PopStyleColor(2); ImGui::PopStyleVar();

        ImGui::SetCursorPos(ImVec2(ws.x - 120, 25));
        ImGui::InvisibleButton("##min", ImVec2(40, 40));
        ImGui::SetCursorPos(ImVec2(ws.x - 60, 25));
        if (ImGui::InvisibleButton("##close", ImVec2(40, 40))) { g_open = false; SaveConfig("config/viper.cfg"); }

        ImGui::End();
        ImGui::PopStyleVar();
    }

    void GetWindowState(bool& menu_visible, bool& overlay_enabled) {
        menu_visible = g_open;
        overlay_enabled = e.enable && !g_paused;
    }

    void InitStyle() {
        ImGuiStyle& s = ImGui::GetStyle();
        s.WindowRounding = 10; s.ChildRounding = 8; s.FrameRounding = 4; s.GrabRounding = 10;
        s.PopupRounding = 6; s.ScrollbarRounding = 4;
        s.WindowPadding = ImVec2(10, 10); s.FramePadding = ImVec2(8, 4);
        s.ItemSpacing = ImVec2(10, 6); s.ItemInnerSpacing = ImVec2(8, 4);
        ImVec4* col = s.Colors;
        col[ImGuiCol_WindowBg] = ImVec4(0, 0, 0, 0);
        col[ImGuiCol_Border] = ImVec4(0.55f, 0.95f, 0.10f, 0.6f);
        col[ImGuiCol_Text] = TextCol;
        col[ImGuiCol_TextDisabled] = ImVec4(0.6f, 0.6f, 0.6f, 1);
        col[ImGuiCol_Button] = ImVec4(0.12f, 0.13f, 0.10f, 1);
        col[ImGuiCol_ButtonHovered] = ImVec4(0.25f, 0.45f, 0.05f, 1);
        col[ImGuiCol_ButtonActive] = ImVec4(0.35f, 0.65f, 0.08f, 1);
        col[ImGuiCol_FrameBg] = ImVec4(0.10f, 0.11f, 0.08f, 0.9f);
        col[ImGuiCol_FrameBgHovered] = ImVec4(0.15f, 0.16f, 0.12f, 1);
        col[ImGuiCol_FrameBgActive] = ImVec4(0.20f, 0.21f, 0.16f, 1);
        col[ImGuiCol_CheckMark] = Accent;
        col[ImGuiCol_SliderGrab] = Accent;
        col[ImGuiCol_SliderGrabActive] = ImVec4(0.7f, 1, 0.2f, 1);
        col[ImGuiCol_Separator] = ImVec4(0.55f, 0.95f, 0.10f, 0.3f);
        col[ImGuiCol_Header] = ImVec4(0.2f, 0.4f, 0.05f, 0.5f);
        col[ImGuiCol_HeaderHovered] = ImVec4(0.3f, 0.6f, 0.08f, 0.7f);
        col[ImGuiCol_HeaderActive] = ImVec4(0.4f, 0.8f, 0.1f, 0.9f);
        col[ImGuiCol_ScrollbarBg] = ImVec4(0.03f, 0.04f, 0.03f, 0.6f);
        col[ImGuiCol_ScrollbarGrab] = ImVec4(0.3f, 0.5f, 0.05f, 1);
    }

} // namespace ViperCode