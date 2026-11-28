// language: C++, file: dexter.h, target: Windows 10/11 x64, MSVC
// VERSAO 9 - enemy_color padrao = #00F0FE (0, 240, 254); mantem money do v8
#pragma once

#include <Windows.h>

#include <cstddef>
#include <cstdint>
#include <string>

namespace Dexter {

    struct Offsets {
        int build_number = 0;

        std::ptrdiff_t dwBuildNumber = 0;
        std::ptrdiff_t dwLocalPlayerController = 0;
        std::ptrdiff_t dwEntityList = 0;
        std::ptrdiff_t dwViewMatrix = 0;
        std::ptrdiff_t dwPlantedC4 = 0;

        std::ptrdiff_t m_hPlayerPawn = 0;
        std::ptrdiff_t m_hController = 0;
        std::ptrdiff_t m_iszPlayerName = 0;

        std::ptrdiff_t m_iHealth = 0;
        std::ptrdiff_t m_iTeamNum = 0;
        std::ptrdiff_t m_ArmorValue = 0;

        std::ptrdiff_t m_pGameSceneNode = 0;
        std::ptrdiff_t m_vecAbsOrigin = 0;
        std::ptrdiff_t m_vOldOrigin = 0;

        std::ptrdiff_t m_pInGameMoneyServices = 0;
        std::ptrdiff_t m_iAccount = 0;
        std::ptrdiff_t m_bIsDefusing = 0;
        std::ptrdiff_t m_flFlashOverlayAlpha = 0;

        std::ptrdiff_t m_pWeaponServices = 0;
        std::ptrdiff_t m_hActiveWeapon = 0;
        std::ptrdiff_t m_AttributeManager = 0;
        std::ptrdiff_t m_Item = 0;
        std::ptrdiff_t m_iItemDefinitionIndex = 0;

        std::ptrdiff_t m_modelState = 0;
    };

    struct Settings {
        bool enabled = true;
        bool enemies = true;
        bool allies = false;

        bool boxes = true;
        bool skeleton = true;
        bool health = true;
        bool armor = true;
        bool names = true;
        bool distance = true;
        bool weapons = true;
        bool money = true;

        float box_thickness = 1.5f;
        float text_size = 12.0f;
        float max_distance_m = 500.0f;
        float opacity = 1.0f;

        // ---- v9: ciano #00F0FE no lugar do rosa antigo ----
        float enemy_color[4] = { 0.0f, 240.0f / 255.0f, 254.0f / 255.0f, 1.0f };
        float team_color[4] = { 0.0f, 1.0f, 0.196f, 1.0f };

        int refresh_ms = 5;
    };

    void Initialize();
    void Shutdown();

    void DrawESP(HDC hdc, int screen_width, int screen_height);
    HWND GameWindow();

    bool LoadOffsets(const char* path);
    bool ApplyOffsets(const Offsets& offsets);
    Offsets CurrentOffsets();

    void SetSettings(const Settings& settings);
    Settings GetSettings();

    void SetDebugBones(bool enabled);
    bool DebugBones();

    std::string Status();
    int GameBuildNumber();
    bool IsAttached();

} // namespace Dexter