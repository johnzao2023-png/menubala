// language: C++, file: dexter.cpp, target: Windows 10/11 x64, MSVC
// VERSAO 10 - arma: icone escala com a box (12-24px), nome da arma acima do icone
//             (centralizados abaixo da box), nome com teto 9-14px; fonte de icone sob
//             demanda por tamanho (familia CS2GunIcons resolvida uma vez, HFONT cacheado)
//             mantem tudo do v9: diagnostico wid/diag no F10 e no Status, dinheiro verde,
//             cabecalho nick+metros, peso adaptativo, dyn_size, branco 250, NONANTIALIASED,
//             filtro da linha pescoco->pe, calibrador F10, barras, fonte esp.ttf
#define NOMINMAX
#include "dexter.h"

#include <Psapi.h>
#include <TlHelp32.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "json.hpp"

#pragma comment(lib, "Psapi.lib")

namespace Dexter {
    namespace {

        using json = nlohmann::json;

        using NtReadVirtualMemoryFn = LONG(WINAPI*)(
            HANDLE, PVOID, PVOID, ULONG, PULONG);

        struct Vec3 { float x = 0.0f, y = 0.0f, z = 0.0f; };

        struct ScreenPoint { float x = 0.0f, y = 0.0f, w = 0.0f; };

        struct ModuleInfo { uintptr_t base = 0; uint32_t size = 0; };

        // ---- "branco" do ESP: 250 nao eh a color-key (255,255,255) do overlay, ----
        // ---- entao o miolo da letra nao some; a olho e identico a branco puro ----
        constexpr COLORREF kEspWhite = RGB(250, 250, 250);
        constexpr COLORREF kMoneyGreen = RGB(0, 255, 100);

        struct PlayerSnapshot {
            uintptr_t controller = 0;
            uintptr_t pawn = 0;

            int team = 0;
            int health = 0;
            int armor = 0;
            int money = 0;
            int weapon_id = 0;

            bool defusing = false;
            float flash_alpha = 0.0f;

            std::string name;
            Vec3 origin;
            std::array<Vec3, 21> bones{};
            std::array<bool, 21> bone_valid{};
            std::array<Vec3, 32> raw_bones{};
            std::array<bool, 32> raw_valid{};
        };

        struct Snapshot {
            bool in_game = false;
            bool c4_planted = false;
            int local_team = 0;
            int game_build = 0;

            Vec3 local_origin;
            Vec3 c4_origin;
            std::array<float, 16> view_matrix{};
            std::vector<PlayerSnapshot> players;
        };

        std::atomic<bool> g_running{ false };
        std::atomic<bool> g_attached{ false };
        std::atomic<int>  g_game_build{ 0 };
        std::atomic<bool> g_debug_bones{ false };
        std::atomic<int>  g_weapon_diag{ 0 };   // v9: ultimo veredito da leitura de arma

        std::thread g_reader_thread;
        std::mutex  g_snapshot_mutex;
        std::mutex  g_offsets_mutex;
        std::mutex  g_settings_mutex;
        std::mutex  g_status_mutex;

        Snapshot  g_snapshot;
        Offsets   g_offsets;
        Settings  g_settings;

        HANDLE g_process = nullptr;
        DWORD  g_pid = 0;
        HWND   g_game_window = nullptr;

        ModuleInfo g_client;
        ModuleInfo g_engine;
        NtReadVirtualMemoryFn g_nt_read = nullptr;

        std::string g_status = "Aguardando inicializacao.";

        constexpr uintptr_t kBoneArrayInsideModelState = 0x80;
        constexpr uintptr_t kBoneStride = 0x20;

        enum Bone : int {
            Pelvis = 0, Spine0, Spine1, Spine2, Spine3, Neck, Head,
            ClavicleL, ShoulderL, ElbowL, HandL,
            ClavicleR, ShoulderR, ElbowR, HandR,
            HipL, KneeL, AnkleL,
            HipR, KneeR, AnkleR,
            BoneCount
        };

        // ---- layout real do CS2: root ocupa o indice 0, esqueleto vive em 1..23 ----
        constexpr std::array<int, BoneCount> kBoneIndices{
            1, 2, 3, 4, 5, 6, 7,        // Pelvis, Spine0..3, Neck, Head
            8, 9, 10, 11,               // ClavicleL, ShoulderL, ElbowL, HandL
            12, 13, 14, 15,             // ClavicleR, ShoulderR, ElbowR, HandR
            17, 18, 19,                 // HipL, KneeL, AnkleL
            21, 22, 23                  // HipR, KneeR, AnkleR
        };

        constexpr std::array<std::pair<int, int>, 16> kBoneLinks{ {
            { Head, Neck },
            { Neck, Spine1 },
            { Spine1, Spine2 },
            { Spine2, Pelvis },
            { Spine1, ShoulderL },
            { ShoulderL, ElbowL },
            { ElbowL, HandL },
            { Spine1, ShoulderR },
            { ShoulderR, ElbowR },
            { ElbowR, HandR },
            { Pelvis, HipL },
            { HipL, KneeL },
            { KneeL, AnkleL },
            { Pelvis, HipR },
            { HipR, KneeR },
            { KneeR, AnkleR }
        } };

        void SetStatus(std::string text) {
            std::lock_guard<std::mutex> lock(g_status_mutex);
            g_status = std::move(text);
        }

        bool ReadRaw(uintptr_t address, void* output, size_t size) {
            if (!g_process || !g_nt_read || !address || !output || !size)
                return false;
            ULONG copied = 0;
            const LONG status = g_nt_read(
                g_process, reinterpret_cast<PVOID>(address), output,
                static_cast<ULONG>(size), &copied);
            return status >= 0 && copied == size;
        }

        template<class T>
        bool Read(uintptr_t address, T& output) {
            return ReadRaw(address, &output, sizeof(T));
        }

        template<class T>
        T ReadOr(uintptr_t address, T fallback = T{}) {
            T value{};
            return Read(address, value) ? value : fallback;
        }

        uintptr_t ResolveEntity(uintptr_t entity_list, uint32_t handle) {
            if (!entity_list || handle == 0xFFFFFFFF)
                return 0;
            const uint32_t index = handle & 0x7FFF;
            const uintptr_t segment =
                ReadOr<uintptr_t>(entity_list + 8 * (index >> 9) + 0x10);
            if (!segment)
                return 0;
            return ReadOr<uintptr_t>(segment + 0x70 * (index & 0x1FF));
        }

        DWORD FindProcessId(const wchar_t* name) {
            HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
            if (snapshot == INVALID_HANDLE_VALUE)
                return 0;
            PROCESSENTRY32W entry{};
            entry.dwSize = sizeof(entry);
            DWORD pid = 0;
            if (Process32FirstW(snapshot, &entry)) {
                do {
                    if (_wcsicmp(entry.szExeFile, name) == 0) {
                        pid = entry.th32ProcessID;
                        break;
                    }
                } while (Process32NextW(snapshot, &entry));
            }
            CloseHandle(snapshot);
            return pid;
        }

        struct WindowSearch { DWORD pid = 0; HWND result = nullptr; };

        BOOL CALLBACK FindMainWindowProc(HWND hwnd, LPARAM parameter) {
            auto* search = reinterpret_cast<WindowSearch*>(parameter);
            DWORD pid = 0;
            GetWindowThreadProcessId(hwnd, &pid);
            if (pid != search->pid || !IsWindowVisible(hwnd))
                return TRUE;
            wchar_t title[256]{};
            GetWindowTextW(hwnd, title, 256);
            if (title[0] != L'\0') {
                search->result = hwnd;
                return FALSE;
            }
            return TRUE;
        }

        HWND FindMainWindow(DWORD pid) {
            WindowSearch search{ pid, nullptr };
            EnumWindows(FindMainWindowProc, reinterpret_cast<LPARAM>(&search));
            return search.result;
        }

        ModuleInfo FindModule(const wchar_t* name) {
            HANDLE snapshot = CreateToolhelp32Snapshot(
                TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, g_pid);
            if (snapshot == INVALID_HANDLE_VALUE)
                return {};
            MODULEENTRY32W entry{};
            entry.dwSize = sizeof(entry);
            ModuleInfo result{};
            if (Module32FirstW(snapshot, &entry)) {
                do {
                    if (_wcsicmp(entry.szModule, name) == 0) {
                        result.base = reinterpret_cast<uintptr_t>(entry.modBaseAddr);
                        result.size = entry.modBaseSize;
                        break;
                    }
                } while (Module32NextW(snapshot, &entry));
            }
            CloseHandle(snapshot);
            return result;
        }

        void CloseProcess() {
            if (g_process) { CloseHandle(g_process); g_process = nullptr; }
            g_pid = 0;
            g_game_window = nullptr;
            g_client = {};
            g_engine = {};
            g_attached.store(false);
            g_game_build.store(0);
            std::lock_guard<std::mutex> lock(g_snapshot_mutex);
            g_snapshot = {};
        }

        bool Attach() {
            g_pid = FindProcessId(L"cs2.exe");
            if (!g_pid) { SetStatus("Aguardando cs2.exe."); return false; }

            g_process = OpenProcess(
                PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, g_pid);
            if (!g_process) {
                SetStatus("OpenProcess falhou; erro Windows " +
                    std::to_string(GetLastError()) + ".");
                return false;
            }

            g_client = FindModule(L"client.dll");
            g_engine = FindModule(L"engine2.dll");
            g_game_window = FindMainWindow(g_pid);

            if (!g_client.base || !g_engine.base || !g_game_window) {
                CloseProcess();
                SetStatus("Aguardando client.dll, engine2.dll e janela do CS2.");
                return false;
            }

            Offsets offsets;
            {
                std::lock_guard<std::mutex> lock(g_offsets_mutex);
                offsets = g_offsets;
            }

            const int build = ReadOr<int>(g_engine.base + offsets.dwBuildNumber);
            g_game_build.store(build);
            g_attached.store(true);
            SetStatus("Conectado ao cs2.exe, PID " + std::to_string(g_pid) + ".");

            Beep(660, 90);
            Beep(990, 140);

            return true;
        }

        float Distance(const Vec3& a, const Vec3& b) {
            const float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
            return std::sqrt(dx * dx + dy * dy + dz * dz);
        }

        Vec3 ReadOrigin(uintptr_t pawn, const Offsets& o) {
            const uintptr_t node = ReadOr<uintptr_t>(pawn + o.m_pGameSceneNode);
            if (node) {
                const Vec3 origin = ReadOr<Vec3>(node + o.m_vecAbsOrigin);
                if (origin.x != 0.0f || origin.y != 0.0f || origin.z != 0.0f)
                    return origin;
            }
            return ReadOr<Vec3>(pawn + o.m_vOldOrigin);
        }

        // ---- v9: cadeia de arma com veredito por etapa, visivel no F10 e no Status ----
        int ReadWeaponId(uintptr_t pawn, uintptr_t entity_list, const Offsets& o) {
            const uintptr_t services = ReadOr<uintptr_t>(pawn + o.m_pWeaponServices);
            if (!services) { g_weapon_diag.store(1); return 0; }
            const uint32_t handle = ReadOr<uint32_t>(services + o.m_hActiveWeapon);
            if (!handle || handle == 0xFFFFFFFF) { g_weapon_diag.store(2); return 0; } // desarmado
            const uintptr_t weapon = ResolveEntity(entity_list, handle);
            if (!weapon) { g_weapon_diag.store(3); return 0; }
            const int id = ReadOr<uint16_t>(
                weapon + o.m_AttributeManager + o.m_Item + o.m_iItemDefinitionIndex);
            if (id <= 0 || id > 2000) { g_weapon_diag.store(4); return 0; } // offsets de arma?
            g_weapon_diag.store(0);
            return id;
        }

        // ---- le os 32 slots crus e mapeia os 21 slots semanticos por cima ----
        void ReadBones(PlayerSnapshot& player, const Offsets& o) {
            const uintptr_t node = ReadOr<uintptr_t>(player.pawn + o.m_pGameSceneNode);
            if (!node) return;
            const uintptr_t bone_array =
                ReadOr<uintptr_t>(node + o.m_modelState + kBoneArrayInsideModelState);
            if (!bone_array) return;

            constexpr int slots = 32;
            std::array<unsigned char, slots* kBoneStride> buffer{};
            if (!ReadRaw(bone_array, buffer.data(), buffer.size()))
                return;

            for (int slot = 0; slot < slots; ++slot) {
                Vec3 bone{};
                std::memcpy(&bone, buffer.data() + slot * kBoneStride, sizeof(Vec3));
                const bool valid =
                    std::isfinite(bone.x) && std::isfinite(bone.y) &&
                    std::isfinite(bone.z) &&
                    (bone.x != 0.0f || bone.y != 0.0f || bone.z != 0.0f);
                player.raw_bones[slot] = bone;
                player.raw_valid[slot] = valid;
            }
            for (int i = 0; i < BoneCount; ++i) {
                const int index = kBoneIndices[i];
                player.bones[i] = player.raw_bones[index];
                player.bone_valid[i] = player.raw_valid[index];
            }
        }

        void ReadPlayers(Snapshot& next, const Offsets& o) {
            const uintptr_t local_controller =
                ReadOr<uintptr_t>(g_client.base + o.dwLocalPlayerController);
            if (!local_controller) return;

            const uint32_t local_pawn_handle =
                ReadOr<uint32_t>(local_controller + o.m_hPlayerPawn);
            const uintptr_t entity_list =
                ReadOr<uintptr_t>(g_client.base + o.dwEntityList);
            const uintptr_t local_pawn = ResolveEntity(entity_list, local_pawn_handle);
            if (!local_pawn) return;

            next.local_team = ReadOr<int>(local_controller + o.m_iTeamNum);
            next.local_origin = ReadOrigin(local_pawn, o);
            next.in_game = true;

            const uintptr_t planted_slot =
                ReadOr<uintptr_t>(g_client.base + o.dwPlantedC4);
            if (planted_slot) {
                const uintptr_t bomb = ReadOr<uintptr_t>(planted_slot);
                const uintptr_t bomb_node = ReadOr<uintptr_t>(bomb + o.m_pGameSceneNode);
                if (bomb_node) {
                    next.c4_origin = ReadOr<Vec3>(bomb_node + o.m_vecAbsOrigin);
                    next.c4_planted = true;
                }
            }

            const Settings settings = GetSettings();
            const float max_units = settings.max_distance_m * 52.4934f;

            for (int index = 1; index <= 64; ++index) {
                const uintptr_t segment =
                    ReadOr<uintptr_t>(entity_list + 8 * (index >> 9) + 0x10);
                if (!segment) continue;

                PlayerSnapshot player{};
                player.controller = ReadOr<uintptr_t>(segment + 0x70 * (index & 0x1FF));
                if (!player.controller) continue;

                const uint32_t pawn_handle =
                    ReadOr<uint32_t>(player.controller + o.m_hPlayerPawn);
                player.pawn = ResolveEntity(entity_list, pawn_handle);
                if (!player.pawn || player.pawn == local_pawn) continue;

                player.health = ReadOr<int>(player.pawn + o.m_iHealth);
                if (player.health <= 0 || player.health > 100) continue;

                player.team = ReadOr<int>(player.controller + o.m_iTeamNum);
                if (player.team != 2 && player.team != 3) continue;

                player.origin = ReadOrigin(player.pawn, o);
                if (Distance(player.origin, next.local_origin) > max_units) continue;

                player.armor = ReadOr<int>(player.pawn + o.m_ArmorValue);
                player.defusing = ReadOr<bool>(player.pawn + o.m_bIsDefusing);
                player.flash_alpha =
                    ReadOr<float>(player.pawn + o.m_flFlashOverlayAlpha);

                char name_buffer[256]{};
                ReadRaw(player.controller + o.m_iszPlayerName,
                    name_buffer, sizeof(name_buffer) - 1);
                player.name = name_buffer;

                const uintptr_t money_services =
                    ReadOr<uintptr_t>(player.controller + o.m_pInGameMoneyServices);
                if (money_services)
                    player.money = ReadOr<int>(money_services + o.m_iAccount);

                player.weapon_id = ReadWeaponId(player.pawn, entity_list, o);
                ReadBones(player, o);

                next.players.push_back(std::move(player));
            }
        }

        void ReaderLoop() {
            while (g_running.load()) {
                if (!g_attached.load()) {
                    CloseProcess();
                    Attach();
                    std::this_thread::sleep_for(std::chrono::milliseconds(500));
                    continue;
                }

                DWORD exit_code = 0;
                if (!GetExitCodeProcess(g_process, &exit_code) ||
                    exit_code != STILL_ACTIVE) {
                    CloseProcess();
                    SetStatus("CS2 encerrou; aguardando novo processo.");
                    continue;
                }

                Offsets offsets;
                {
                    std::lock_guard<std::mutex> lock(g_offsets_mutex);
                    offsets = g_offsets;
                }

                Snapshot next{};
                next.game_build = ReadOr<int>(g_engine.base + offsets.dwBuildNumber);
                g_game_build.store(next.game_build);

                if (ReadRaw(g_client.base + offsets.dwViewMatrix,
                    next.view_matrix.data(), sizeof(next.view_matrix))) {
                    ReadPlayers(next, offsets);
                }

                {
                    std::lock_guard<std::mutex> lock(g_snapshot_mutex);
                    g_snapshot = std::move(next);
                }

                const int delay = std::clamp(GetSettings().refresh_ms, 1, 20);
                std::this_thread::sleep_for(std::chrono::milliseconds(delay));
            }
            CloseProcess();
        }

        // ================= GDI =================

        std::unordered_map<std::string, HFONT>  g_font_cache;
        std::unordered_map<int, HPEN>           g_pen_cache;
        std::unordered_map<int, HBRUSH>         g_brush_cache;

        bool  g_weapon_font_loaded = false;
        std::string g_weapon_font_path;
        std::string g_weapon_font_family;  // v10: familia resolvida; fontes por tamanho via cache

        std::string g_esp_font_family;   // familia resolvida do ttf do ESP
        std::string g_esp_font_path;     // caminho carregado, para remover no shutdown

        // ---- le o nome da familia direto da tabela 'name' do ttf (big-endian) ----
        std::string ReadTtfFamily(const char* path) {
            std::ifstream file(path, std::ios::binary);
            if (!file) return {};
            std::vector<unsigned char> buf(
                (std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
            if (buf.size() < 12) return {};

            auto u16 = [&](size_t o) -> unsigned {
                return (unsigned)((buf[o] << 8) | buf[o + 1]); };
            auto u32 = [&](size_t o) -> unsigned {
                return (unsigned)((buf[o] << 24) | (buf[o + 1] << 16) |
                    (buf[o + 2] << 8) | buf[o + 3]); };

            const unsigned tables = u16(4);
            size_t name_off = 0;
            bool found = false;
            for (unsigned i = 0; i < tables; ++i) {
                const size_t e = 12 + (size_t)i * 16;
                if (e + 16 > buf.size()) break;
                if (buf[e] == 'n' && buf[e + 1] == 'a' &&
                    buf[e + 2] == 'm' && buf[e + 3] == 'e') {
                    name_off = u32(e + 8);
                    found = true;
                    break;
                }
            }
            if (!found || name_off + 6 > buf.size()) return {};

            const unsigned count = u16(name_off + 2);
            const unsigned str_off = u16(name_off + 4);
            int best_score = -1;
            size_t best_off = 0;
            unsigned best_len = 0;
            int best_plat = 0;
            for (unsigned i = 0; i < count; ++i) {
                const size_t r = name_off + 6 + (size_t)i * 12;
                if (r + 12 > buf.size()) break;
                const unsigned plat = u16(r);
                const unsigned name_id = u16(r + 6);
                const unsigned len = u16(r + 8);
                const unsigned off = u16(r + 10);
                if (name_id != 1 && name_id != 16) continue; // 1=familia, 16=familia tipografica
                const int score = (name_id == 16 ? 2 : 1) + (plat == 3 ? 4 : (plat == 1 ? 2 : 0));
                if (score > best_score) {
                    best_score = score; best_off = off; best_len = len; best_plat = (int)plat;
                }
            }
            if (best_score < 0) return {};
            if (name_off + str_off + best_off + best_len > buf.size()) return {};

            const unsigned char* s = buf.data() + name_off + str_off + best_off;
            std::string out;
            if (best_plat == 3) { // UTF-16BE: pega so o plano basico
                for (unsigned i = 0; i + 1 < best_len; i += 2)
                    if (s[i] == 0 && s[i + 1] >= 0x20 && s[i + 1] < 0x7F)
                        out += (char)s[i + 1];
            }
            else {              // Mac Roman: ascii aproveitavel
                for (unsigned i = 0; i < best_len; ++i)
                    if (s[i] >= 0x20 && s[i] < 0x7F) out += (char)s[i];
            }
            return out;
        }

        // ---- v10: so resolve familia + registra o recurso; o HFONT de cada tamanho ----
        // ---- sai de GetIconFont, cacheado como o resto ----
        void InitWeaponFont(int size = 22) {
            (void)size;
            const char* candidates[] = { "assets/CS2GunIcons.ttf", "CS2GunIcons.ttf" };
            for (const char* path : candidates) {
                if (GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES) continue;
                std::string family = ReadTtfFamily(path);
                if (family.empty()) continue;
                if (AddFontResourceExA(path, FR_PRIVATE, 0) <= 0) continue;
                g_weapon_font_family = family;
                g_weapon_font_path = path;
                g_weapon_font_loaded = true;
                return;
            }
            g_weapon_font_loaded = false;
            SetStatus("CS2GunIcons.ttf nao encontrado; icones de arma desativados.");
        }

        // ---- fonte do ESP: assets/esp.ttf > assets/font.ttf > Arial ----
        void InitEspFont() {
            const char* candidates[] = { "assets/esp.ttf", "assets/font.ttf" };
            for (const char* path : candidates) {
                if (GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES) continue;
                std::string family = ReadTtfFamily(path);
                if (family.empty()) continue;
                if (AddFontResourceExA(path, FR_PRIVATE, 0) <= 0) continue;
                g_esp_font_family = family;
                g_esp_font_path = path;
                return;
            }
            g_esp_font_family = "Arial";
        }

        HFONT GetFont(const char* name, int size, int weight = FW_NORMAL) {
            // ---- todo pedido de "Arial" vira a fonte custom do ESP, se existir ----
            if (std::strcmp(name, "Arial") == 0 && !g_esp_font_family.empty())
                name = g_esp_font_family.c_str();
            std::string key = std::string(name) + "_" + std::to_string(size) +
                "_" + std::to_string(weight);
            auto it = g_font_cache.find(key);
            if (it == g_font_cache.end()) {
                it = g_font_cache.emplace(key, CreateFontA(size, 0, 0, 0, weight,
                    FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                    CLIP_DEFAULT_PRECIS, NONANTIALIASED_QUALITY,
                    DEFAULT_PITCH | FF_DONTCARE, name)).first;
            }
            return it->second;
        }

        // ---- v10: fonte de icone no tamanho pedido, cacheada por tamanho ----
        HFONT GetIconFont(int size) {
            if (g_weapon_font_family.empty()) return nullptr;
            std::string key = "icon_" + std::to_string(size);
            auto it = g_font_cache.find(key);
            if (it == g_font_cache.end()) {
                it = g_font_cache.emplace(key, CreateFontA(size, 0, 0, 0, FW_NORMAL,
                    FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_TT_PRECIS,
                    CLIP_DEFAULT_PRECIS, NONANTIALIASED_QUALITY,
                    DEFAULT_PITCH | FF_DONTCARE, g_weapon_font_family.c_str())).first;
            }
            return it->second;
        }

        HPEN GetPen(COLORREF color, int thickness = 1) {
            const int key = (int)color + thickness * 1000000;
            auto it = g_pen_cache.find(key);
            if (it == g_pen_cache.end())
                it = g_pen_cache.emplace(key, CreatePen(PS_SOLID, thickness, color)).first;
            return it->second;
        }

        HBRUSH GetBrush(COLORREF color) {
            const int key = (int)color;
            auto it = g_brush_cache.find(key);
            if (it == g_brush_cache.end())
                it = g_brush_cache.emplace(key, CreateSolidBrush(color)).first;
            return it->second;
        }

        void CleanupCache() {
            for (auto& p : g_font_cache) DeleteObject(p.second);
            g_font_cache.clear();
            for (auto& p : g_pen_cache) DeleteObject(p.second);
            g_pen_cache.clear();
            for (auto& p : g_brush_cache) DeleteObject(p.second);
            g_brush_cache.clear();
            if (g_weapon_font_loaded) {
                RemoveFontResourceExA(g_weapon_font_path.c_str(), FR_PRIVATE, 0);
                g_weapon_font_loaded = false;
            }
            if (!g_esp_font_path.empty()) {
                RemoveFontResourceExA(g_esp_font_path.c_str(), FR_PRIVATE, 0);
                g_esp_font_path.clear();
            }
        }

        void DrawLine(HDC hdc, int x1, int y1, int x2, int y2,
            COLORREF color, int thickness = 1) {
            HPEN pen = GetPen(color, thickness);
            HPEN old = (HPEN)SelectObject(hdc, pen);
            MoveToEx(hdc, x1, y1, NULL);
            LineTo(hdc, x2, y2);
            SelectObject(hdc, old);
        }

        void DrawFilledBox(HDC hdc, float x, float y, float w, float h, COLORREF color) {
            RECT rect = { (LONG)x, (LONG)y, (LONG)(x + w), (LONG)(y + h) };
            FillRect(hdc, &rect, GetBrush(color));
        }

        void DrawCornerBox(HDC hdc, int x, int y, int width, int height,
            COLORREF color, int thickness) {
            const int corner = width / 4;
            HPEN pen = GetPen(color, thickness);
            HPEN old = (HPEN)SelectObject(hdc, pen);

            MoveToEx(hdc, x, y + corner, NULL);
            LineTo(hdc, x, y);
            LineTo(hdc, x + corner, y);

            MoveToEx(hdc, x + width - corner, y, NULL);
            LineTo(hdc, x + width, y);
            LineTo(hdc, x + width, y + corner);

            MoveToEx(hdc, x + width, y + height - corner, NULL);
            LineTo(hdc, x + width, y + height);
            LineTo(hdc, x + width - corner, y + height);

            MoveToEx(hdc, x + corner, y + height, NULL);
            LineTo(hdc, x, y + height);
            LineTo(hdc, x, y + height - corner);

            SelectObject(hdc, old);
        }

        void DrawBarOutlined(HDC hdc, int x, int y, int width, int height,
            float percentage, COLORREF barColor, COLORREF bgColor, COLORREF outlineColor) {
            RECT bg = { x, y, x + width, y + height };
            FillRect(hdc, &bg, GetBrush(bgColor));

            const int filled = (int)(height * percentage / 100.0f);
            if (filled > 0) {
                RECT bar = { x, y + height - filled, x + width, y + height };
                FillRect(hdc, &bar, GetBrush(barColor));
            }

            HPEN pen = GetPen(outlineColor, 1);
            HPEN old_pen = (HPEN)SelectObject(hdc, pen);
            HBRUSH null_brush = (HBRUSH)GetStockObject(NULL_BRUSH);
            HBRUSH old_brush = (HBRUSH)SelectObject(hdc, null_brush);
            Rectangle(hdc, x, y, x + width, y + height);
            SelectObject(hdc, old_pen);
            SelectObject(hdc, old_brush);
        }

        // ---- contorno preto: 4 passadas ortogonais, fino o bastante para fonte fina ----
        void OutlineText(HDC hdc, int x, int y, const char* text, int len) {
            SetTextColor(hdc, RGB(0, 0, 0));
            TextOutA(hdc, x - 1, y, text, len);
            TextOutA(hdc, x + 1, y, text, len);
            TextOutA(hdc, x, y - 1, text, len);
            TextOutA(hdc, x, y + 1, text, len);
        }

        // ---- peso adaptativo: >= 16px (perto) faux-bold + contorno duplo; ----
        // ---- abaixo disso (longe) passada unica, senao vira blob preto ----
        void RenderTextOutlined(HDC hdc, int x, int y, const char* text,
            COLORREF color, int fontSize) {
            HFONT font = GetFont("Arial", fontSize, FW_BOLD);
            HFONT old = (HFONT)SelectObject(hdc, font);
            SetBkMode(hdc, TRANSPARENT);
            const int len = (int)strlen(text);
            const bool heavy = fontSize >= 16;
            OutlineText(hdc, x, y, text, len);
            if (heavy) OutlineText(hdc, x + 1, y, text, len);
            SetTextColor(hdc, color);
            TextOutA(hdc, x, y, text, len);
            if (heavy) TextOutA(hdc, x + 1, y, text, len);
            SelectObject(hdc, old);
        }

        void RenderTextOutlinedCentered(HDC hdc, int centerX, int centerY,
            const char* text, COLORREF color, int fontSize) {
            HFONT font = GetFont("Arial", fontSize, FW_BOLD);
            HFONT old = (HFONT)SelectObject(hdc, font);
            SetBkMode(hdc, TRANSPARENT);
            SIZE size;
            const int len = (int)strlen(text);
            GetTextExtentPoint32A(hdc, text, len, &size);
            const int x = centerX - size.cx / 2;
            const int y = centerY - size.cy / 2;
            const bool heavy = fontSize >= 16;
            OutlineText(hdc, x, y, text, len);
            if (heavy) OutlineText(hdc, x + 1, y, text, len);
            SetTextColor(hdc, color);
            TextOutA(hdc, x, y, text, len);
            if (heavy) TextOutA(hdc, x + 1, y, text, len);
            SelectObject(hdc, old);
        }

        void RenderTextOutlinedRight(HDC hdc, int rightX, int y, const char* text,
            COLORREF color, int fontSize) {
            HFONT font = GetFont("Arial", fontSize, FW_BOLD);
            HFONT old = (HFONT)SelectObject(hdc, font);
            SetBkMode(hdc, TRANSPARENT);
            SIZE size;
            const int len = (int)strlen(text);
            GetTextExtentPoint32A(hdc, text, len, &size);
            const int x = rightX - size.cx;
            const bool heavy = fontSize >= 16;
            OutlineText(hdc, x, y, text, len);
            if (heavy) OutlineText(hdc, x + 1, y, text, len);
            SetTextColor(hdc, color);
            TextOutA(hdc, x, y, text, len);
            if (heavy) TextOutA(hdc, x + 1, y, text, len);
            SelectObject(hdc, old);
        }

        // ---- v10: icone no tamanho pedido, vindo de GetIconFont ----
        void RenderWeaponIconCentered(HDC hdc, int centerX, int centerY,
            const char* icon, COLORREF color, int fontSize) {
            HFONT font = GetIconFont(fontSize);
            if (!font) return;
            HFONT old = (HFONT)SelectObject(hdc, font);
            SetBkMode(hdc, TRANSPARENT);
            const int len = (int)strlen(icon);
            SIZE size;
            GetTextExtentPoint32A(hdc, icon, len, &size);
            const int x = centerX - size.cx / 2;
            const int y = centerY - size.cy / 2;
            OutlineText(hdc, x, y, icon, len);
            SetTextColor(hdc, color);
            TextOutA(hdc, x, y, icon, len);
            SelectObject(hdc, old);
        }

        // ================= projecao / nomes / icones =================

        ScreenPoint WorldToScreen(const Vec3& point,
            const std::array<float, 16>& matrix, float width, float height) {
            const float clip_x = matrix[0] * point.x + matrix[1] * point.y +
                matrix[2] * point.z + matrix[3];
            const float clip_y = matrix[4] * point.x + matrix[5] * point.y +
                matrix[6] * point.z + matrix[7];
            const float w = matrix[12] * point.x + matrix[13] * point.y +
                matrix[14] * point.z + matrix[15];
            if (w < 0.01f)
                return { 0.0f, 0.0f, w };
            const float inv_w = 1.0f / w;
            return {
                width * 0.5f + clip_x * inv_w * width * 0.5f,
                height * 0.5f - clip_y * inv_w * height * 0.5f,
                w
            };
        }

        bool InBounds(const ScreenPoint& p, int width, int height) {
            return p.x >= 0.0f && p.x <= (float)width &&
                p.y >= 0.0f && p.y <= (float)height;
        }

        const char* WeaponName(int id) {
            switch (id) {
            case 1: return "DEAGLE";
            case 2: return "DUAL BERETTAS";
            case 3: return "FIVE-SEVEN";
            case 4: return "GLOCK-18";
            case 7: return "AK-47";
            case 8: return "AUG";
            case 9: return "AWP";
            case 10: return "FAMAS";
            case 11: return "G3SG1";
            case 13: return "GALIL AR";
            case 14: return "M249";
            case 16: return "M4A4";
            case 17: return "MAC-10";
            case 19: return "P90";
            case 23: return "MP5-SD";
            case 24: return "UMP-45";
            case 25: return "XM1014";
            case 26: return "PP-BIZON";
            case 27: return "MAG-7";
            case 28: return "NEGEV";
            case 29: return "SAWED-OFF";
            case 30: return "TEC-9";
            case 31: return "ZEUS x27";
            case 32: return "P2000";
            case 33: return "MP7";
            case 34: return "MP9";
            case 35: return "NOVA";
            case 36: return "P250";
            case 38: return "SCAR-20";
            case 39: return "SG 553";
            case 40: return "SSG 08";
            case 60: return "M4A1-S";
            case 61: return "USP-S";
            case 63: return "CZ75-AUTO";
            case 64: return "R8 REVOLVER";
            case 500: return "BAYONET";
            case 503: return "CLASSIC KNIFE";
            case 505: return "FLIP KNIFE";
            case 506: return "GUT KNIFE";
            case 507: return "KARAMBIT";
            case 508: return "M9 BAYONET";
            case 509: return "HUNTSMAN";
            case 512: return "FALCHION";
            case 514: return "BOWIE";
            case 515: return "BUTTERFLY";
            case 516: return "SHADOW DAGGERS";
            case 517: return "PARACORD";
            case 518: return "SURVIVAL";
            case 519: return "URSUS";
            case 520: return "NAVAJA";
            case 521: return "NOMAD";
            case 522: return "STILETTO";
            case 523: return "TALON";
            case 525: return "SKELETON";
            case 526: return "KUKRI";
            default: return nullptr;
            }
        }

        const char* WeaponIcon(int id) {
            switch (id) {
            case 7: return "W";
            case 16: return "T";
            case 60: return "T";
            case 9: return "Z";
            case 1: return "A";
            case 10: return "R";
            case 13: return "Q";
            case 4: return "D";
            case 32: return "E";
            case 36: return "F";
            case 39: return "V";
            case 8: return "U";
            case 17: return "K";
            case 34: return "O";
            case 33: return "N";
            case 23: return "x";
            case 28: return "f";
            case 35: return "e";
            case 19: return "P";
            case 40: return "a";
            case 38: return "Y";
            case 11: return "X";
            case 29: return "c";
            case 25: return "b";
            case 24: return "L";
            case 14: return "g";
            case 61: return "G";
            case 2: return "B";
            case 3: return "C";
            case 30: return "H";
            case 63: return "I";
            case 64: return "J";
            case 26: return "M";
            case 27: return "d";
            case 31: return "h";
            case 43: return "i";
            case 44: return "j";
            case 45: return "k";
            case 46: return "l";
            case 47: return "m";
            case 48: return "n";
            case 49: return "o";
            case 500: return "1";
            case 505: return "2";
            case 506: return "3";
            case 507: return "4";
            case 508: return "5";
            case 509: return "6";
            case 512: return "0";
            case 514: return "7";
            case 515: return "8";
            case 516: return "9";
            case 41: case 42: case 503: case 517: case 518:
            case 519: case 520: case 521: case 522: case 523:
            case 525: case 526:
                return "";
            default: return nullptr;
            }
        }

    } // namespace

    // ================= API publica =================

    void Initialize() {
        if (g_running.exchange(true))
            return;
        g_nt_read = reinterpret_cast<NtReadVirtualMemoryFn>(
            GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtReadVirtualMemory"));
        if (!g_nt_read) {
            g_running.store(false);
            SetStatus("NtReadVirtualMemory nao encontrada.");
            return;
        }
        InitWeaponFont(22);
        InitEspFont();
        LoadOffsets("offsets.json");
        g_reader_thread = std::thread(ReaderLoop);
    }

    void Shutdown() {
        if (!g_running.exchange(false))
            return;
        if (g_reader_thread.joinable())
            g_reader_thread.join();
        CloseProcess();
        CleanupCache();
    }

    HWND GameWindow() { return g_game_window; }

    bool LoadOffsets(const char* path) {
        try {
            std::ifstream file(path);
            if (!file) return false;
            const json data = json::parse(file);
            Offsets parsed{};

            auto number = [&](const char* key, std::ptrdiff_t& target) {
                if (data.contains(key) && data.at(key).is_number_integer())
                    target = data.at(key).get<std::ptrdiff_t>();
                };
            auto integer = [&](const char* key, int& target) {
                if (data.contains(key) && data.at(key).is_number_integer())
                    target = data.at(key).get<int>();
                };

            integer("build_number", parsed.build_number);
            number("dwBuildNumber", parsed.dwBuildNumber);
            number("dwLocalPlayerController", parsed.dwLocalPlayerController);
            number("dwEntityList", parsed.dwEntityList);
            number("dwViewMatrix", parsed.dwViewMatrix);
            number("dwPlantedC4", parsed.dwPlantedC4);
            number("m_hPlayerPawn", parsed.m_hPlayerPawn);
            number("m_hController", parsed.m_hController);
            number("m_iszPlayerName", parsed.m_iszPlayerName);
            number("m_iHealth", parsed.m_iHealth);
            number("m_iTeamNum", parsed.m_iTeamNum);
            number("m_ArmorValue", parsed.m_ArmorValue);
            number("m_pGameSceneNode", parsed.m_pGameSceneNode);
            number("m_vecAbsOrigin", parsed.m_vecAbsOrigin);
            number("m_vOldOrigin", parsed.m_vOldOrigin);
            number("m_pInGameMoneyServices", parsed.m_pInGameMoneyServices);
            number("m_iAccount", parsed.m_iAccount);
            number("m_bIsDefusing", parsed.m_bIsDefusing);
            number("m_flFlashOverlayAlpha", parsed.m_flFlashOverlayAlpha);
            number("m_pWeaponServices", parsed.m_pWeaponServices);
            number("m_hActiveWeapon", parsed.m_hActiveWeapon);
            number("m_AttributeManager", parsed.m_AttributeManager);
            number("m_Item", parsed.m_Item);
            number("m_iItemDefinitionIndex", parsed.m_iItemDefinitionIndex);
            number("m_modelState", parsed.m_modelState);

            return ApplyOffsets(parsed);
        }
        catch (...) {
            SetStatus("offsets.json invalido.");
            return false;
        }
    }

    bool ApplyOffsets(const Offsets& offsets) {
        if (!offsets.dwLocalPlayerController || !offsets.dwEntityList ||
            !offsets.dwViewMatrix || !offsets.m_hPlayerPawn ||
            !offsets.m_iHealth || !offsets.m_pGameSceneNode)
            return false;

        {
            std::lock_guard<std::mutex> lock(g_offsets_mutex);
            g_offsets = offsets;
        }
        {
            std::lock_guard<std::mutex> lock(g_snapshot_mutex);
            g_snapshot = {};
        }
        SetStatus("Offsets do build " + std::to_string(offsets.build_number) +
            " aplicados.");
        return true;
    }

    Offsets CurrentOffsets() {
        std::lock_guard<std::mutex> lock(g_offsets_mutex);
        return g_offsets;
    }

    void SetSettings(const Settings& settings) {
        std::lock_guard<std::mutex> lock(g_settings_mutex);
        g_settings = settings;
    }

    Settings GetSettings() {
        std::lock_guard<std::mutex> lock(g_settings_mutex);
        return g_settings;
    }

    void SetDebugBones(bool enabled) { g_debug_bones.store(enabled); }
    bool DebugBones() { return g_debug_bones.load(); }

    // ---- v9: o status carrega o veredito da ultima leitura de arma ----
    std::string Status() {
        std::lock_guard<std::mutex> lock(g_status_mutex);
        std::string s = g_status;
        const int diag = g_weapon_diag.load();
        if (diag == 1) s += " | arma: m_pWeaponServices nulo";
        else if (diag == 2) s += " | arma: alvo desarmado (sem icone mesmo)";
        else if (diag == 3) s += " | arma: entidade da arma nao resolveu";
        else if (diag == 4) s += " | arma: id invalido (atualize os offsets)";
        return s;
    }

    int GameBuildNumber() { return g_game_build.load(); }
    bool IsAttached() { return g_attached.load(); }

    // ================= desenho do ESP =================

    void DrawESP(HDC hdc, int screen_width, int screen_height) {
        if (!hdc || screen_width <= 0 || screen_height <= 0)
            return;

        const Settings settings = GetSettings();
        if (!settings.enabled)
            return;

        Snapshot snap;
        {
            std::lock_guard<std::mutex> lock(g_snapshot_mutex);
            snap = g_snapshot;
        }
        if (!snap.in_game)
            return;

        const float W = (float)screen_width;
        const float H = (float)screen_height;
        const int text_size = (int)std::round(settings.text_size);
        const int box_thickness = (int)std::max(1.0f, settings.box_thickness);

        const COLORREF enemy_color = RGB(
            (int)(settings.enemy_color[0] * 255.0f),
            (int)(settings.enemy_color[1] * 255.0f),
            (int)(settings.enemy_color[2] * 255.0f));
        const COLORREF team_color = RGB(
            (int)(settings.team_color[0] * 255.0f),
            (int)(settings.team_color[1] * 255.0f),
            (int)(settings.team_color[2] * 255.0f));

        if (snap.c4_planted) {
            const ScreenPoint c4 =
                WorldToScreen(snap.c4_origin, snap.view_matrix, W, H);
            if (c4.w >= 0.01f) {
                const float dist = Distance(snap.local_origin, snap.c4_origin);
                const float rounded = std::round(dist / 500.0f);
                const float h = 10.0f - rounded;
                const float w = h * 1.4f;
                DrawFilledBox(hdc, c4.x - w / 2.0f, c4.y - h / 2.0f, w, h, enemy_color);
                RenderTextOutlinedCentered(hdc, (int)c4.x, (int)c4.y - 15,
                    "C4", RGB(255, 50, 50), 10);
            }
        }

        // ---- alvo do calibrador: jogador mais proximo do local ----
        int debug_index = -1;
        if (g_debug_bones.load()) {
            float best = 1e30f;
            for (size_t i = 0; i < snap.players.size(); ++i) {
                const float d = Distance(snap.local_origin, snap.players[i].origin);
                if (d < best) { best = d; debug_index = (int)i; }
            }
        }

        char text_buffer[64];

        for (const PlayerSnapshot& player : snap.players) {
            const bool enemy = player.team != snap.local_team;
            if (enemy && !settings.enemies) continue;
            if (!enemy && !settings.allies) continue;

            std::array<ScreenPoint, BoneCount> bone_screen{};
            std::array<bool, BoneCount> bone_ok{};
            if (settings.skeleton) {
                for (int i = 0; i < BoneCount; ++i) {
                    bone_screen[i] =
                        WorldToScreen(player.bones[i], snap.view_matrix, W, H);
                    bone_ok[i] = player.bone_valid[i] && bone_screen[i].w >= 0.01f;
                }
            }

            const ScreenPoint feet =
                WorldToScreen(player.origin, snap.view_matrix, W, H);
            Vec3 head_world = player.origin;
            head_world.z += 75.0f;
            const ScreenPoint head =
                WorldToScreen(head_world, snap.view_matrix, W, H);

            if (feet.w < 0.01f || head.w < 0.01f)
                continue;
            if (!InBounds(feet, screen_width, screen_height) &&
                !InBounds(head, screen_width, screen_height))
                continue;

            float screen_top = head.y;
            float screen_bottom = feet.y;
            float height = screen_bottom - screen_top;
            if (height < 5.0f)
                continue;

            float width = height / 2.4f;
            float center_x = (head.x + feet.x) * 0.5f;

            const float padding = height * 0.08f;
            screen_top -= padding;
            height += padding;
            width += padding * 2.0f;

            const COLORREF esp_color = enemy ? enemy_color : team_color;

            // ---- skeleton: guarda de distancia + filtro da linha que cruza o corpo ----
            if (settings.skeleton) {
                const int outline = (height > 60.0f) ? 3 : 1;
                const float max_link = height * 1.25f;
                for (const auto& link : kBoneLinks) {
                    if (!bone_ok[link.first] || !bone_ok[link.second])
                        continue;
                    const float dx = bone_screen[link.first].x - bone_screen[link.second].x;
                    const float dy = bone_screen[link.first].y - bone_screen[link.second].y;
                    if (dx * dx + dy * dy > max_link * max_link) continue;
                    // ---- nenhum osso real liga topo do corpo em pe: isso eh a linha parasita ----
                    const float ta = (bone_screen[link.first].y - screen_top) / height;
                    const float tb = (bone_screen[link.second].y - screen_top) / height;
                    const bool a_up = ta < 0.40f, b_up = tb < 0.40f;
                    const bool a_dn = ta > 0.70f, b_dn = tb > 0.70f;
                    if ((a_up && b_dn) || (b_up && a_dn)) continue;
                    DrawLine(hdc,
                        (int)bone_screen[link.first].x, (int)bone_screen[link.first].y,
                        (int)bone_screen[link.second].x, (int)bone_screen[link.second].y,
                        RGB(0, 0, 0), outline);
                    DrawLine(hdc,
                        (int)bone_screen[link.first].x, (int)bone_screen[link.first].y,
                        (int)bone_screen[link.second].x, (int)bone_screen[link.second].y,
                        esp_color, 1);
                }
            }

            // ---- calibrador: cruzes amarelas + wid/diag no jogador mais proximo ----
            if (debug_index >= 0 && &player == &snap.players[(size_t)debug_index]) {
                for (int slot = 0; slot < 32; ++slot) {
                    if (!player.raw_valid[slot]) continue;
                    const ScreenPoint p =
                        WorldToScreen(player.raw_bones[slot], snap.view_matrix, W, H);
                    if (p.w < 0.01f) continue;
                    DrawLine(hdc, (int)p.x - 4, (int)p.y, (int)p.x + 4, (int)p.y, RGB(255, 255, 0), 1);
                    DrawLine(hdc, (int)p.x, (int)p.y - 4, (int)p.x, (int)p.y + 4, RGB(255, 255, 0), 1);
                    char lbl[8];
                    std::snprintf(lbl, sizeof(lbl), "%d", slot);
                    RenderTextOutlined(hdc, (int)p.x + 5, (int)p.y - 6, lbl, RGB(255, 255, 0), 12);
                }
                char wid[64];
                std::snprintf(wid, sizeof(wid), "wid=%d diag=%d",
                    player.weapon_id, g_weapon_diag.load());
                RenderTextOutlined(hdc, (int)(center_x - 60),
                    (int)(screen_top + height) + 22, wid, RGB(255, 255, 0), 12);
            }

            if (settings.boxes) {
                DrawCornerBox(hdc,
                    (int)(center_x - width / 2.0f), (int)screen_top,
                    (int)width, (int)height, esp_color, box_thickness);
            }

            // ---- barras hp/colete: barras primeiro, textos depois, sem colisao ----
            const int bar_width = (int)std::clamp(height * 0.05f, 3.0f, 6.0f);
            const int num_font = (int)std::clamp(height * 0.14f, 10.0f, 20.0f);
            const int bar_y = (int)screen_top;
            const int bar_h = (int)height;
            const int hp_x = (int)(center_x - width / 2.0f) - 6 - bar_width;
            const int armor_x = (int)(center_x + width / 2.0f) + 6;

            const int hp_clamped = std::clamp(player.health, 0, 100);
            const int armor_clamped = std::clamp(player.armor, 0, 100);
            COLORREF hp_color = RGB(0, 255, 50);
            if (hp_clamped <= 70) hp_color = RGB(255, 255, 0);
            if (hp_clamped <= 40) hp_color = RGB(255, 30, 30);

            if (settings.health && hp_clamped > 0)
                DrawBarOutlined(hdc, hp_x, bar_y, bar_width, bar_h,
                    (float)hp_clamped, hp_color, RGB(20, 20, 20), RGB(0, 0, 0));
            if (settings.armor && armor_clamped > 0)
                DrawBarOutlined(hdc, armor_x, bar_y, bar_width, bar_h,
                    (float)armor_clamped, RGB(0, 150, 255), RGB(20, 20, 20), RGB(0, 0, 0));

            if (settings.health && hp_clamped > 0) {
                std::snprintf(text_buffer, sizeof(text_buffer), "%d", hp_clamped);
                RenderTextOutlinedRight(hdc, hp_x - 4, bar_y - 2,
                    text_buffer, hp_color, num_font);
            }
            if (settings.armor && armor_clamped > 0) {
                std::snprintf(text_buffer, sizeof(text_buffer), "%d", armor_clamped);
                RenderTextOutlined(hdc, armor_x + bar_width + 4,
                    bar_y + bar_h - num_font, text_buffer, RGB(0, 150, 255), num_font);
            }

            // ---- dinheiro verde na coluna esquerda, colado na barra de HP ----
            if (settings.money) {
                char money_buffer[32];
                std::snprintf(money_buffer, sizeof(money_buffer), "$%d", player.money);
                RenderTextOutlinedRight(hdc, hp_x - 4, bar_y + num_font + 2,
                    money_buffer, kMoneyGreen, num_font);
            }

            // ---- texto escala com a box: perto fica grande, longe nunca abaixo do slider ----
            const int dyn_size = (int)std::clamp(height * 0.16f,
                (float)text_size, (float)text_size * 2.2f);

            // ---- cabecalho acima da box: nick + metros juntos, centralizados ----
            const bool has_name = settings.names && !player.name.empty();
            const bool has_dist = settings.distance;
            if (has_name || has_dist) {
                const float meters =
                    Distance(snap.local_origin, player.origin) / 52.4934f;
                char combo[320];
                if (has_name && has_dist)
                    std::snprintf(combo, sizeof(combo), "%s  %.0fm",
                        player.name.c_str(), meters);
                else if (has_name)
                    std::snprintf(combo, sizeof(combo), "%s", player.name.c_str());
                else
                    std::snprintf(combo, sizeof(combo), "%.0fm", meters);
                RenderTextOutlinedCentered(hdc, (int)center_x,
                    (int)screen_top - dyn_size / 2 - 4, combo, kEspWhite, dyn_size);
            }

            // ---- v10: pilha abaixo da box = nome da arma (pequeno) em cima, icone escalado embaixo ----
            if (settings.weapons && player.weapon_id > 0) {
                const int wt_size = std::clamp(dyn_size - 4, 9, 14);   // nome: teto baixo
                const int icon_size = std::clamp(dyn_size + 2, 12, 24);  // icone: encolhe com a box
                const int below_y = (int)(screen_top + height) + 4;
                if (const char* weapon = WeaponName(player.weapon_id)) {
                    RenderTextOutlinedCentered(hdc, (int)center_x,
                        below_y + wt_size / 2, weapon, kEspWhite, wt_size);
                }
                if (g_weapon_font_loaded) {
                    if (const char* icon = WeaponIcon(player.weapon_id)) {
                        if (icon[0] != '\0') {
                            RenderWeaponIconCentered(hdc, (int)center_x,
                                below_y + wt_size + 2 + icon_size / 2,
                                icon, kEspWhite, icon_size);
                        }
                    }
                }
            }
        }
    }

} // namespace Dexter