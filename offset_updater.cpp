// language: C++20, file: offset_updater.cpp, target: Windows 10/11 x64, MSVC
#define NOMINMAX
#include "offset_updater.h"
#include "dexter.h"

#include <Windows.h>
#include <winhttp.h>

#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>

#include "json.hpp"

#pragma comment(lib, "winhttp.lib")

namespace OffsetUpdater {
    namespace {

        using json = nlohmann::json;
        namespace fs = std::filesystem;

        std::string Download(const wchar_t* path) {
            HINTERNET session = WinHttpOpen(
                L"DexterOffsetUpdater/1.0",
                WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                WINHTTP_NO_PROXY_NAME,
                WINHTTP_NO_PROXY_BYPASS,
                0);

            if (!session)
                throw std::runtime_error("WinHttpOpen falhou.");

            WinHttpSetTimeouts(session, 10000, 10000, 10000, 20000);

            HINTERNET connection = WinHttpConnect(
                session, L"raw.githubusercontent.com", INTERNET_DEFAULT_HTTPS_PORT, 0);

            if (!connection) {
                WinHttpCloseHandle(session);
                throw std::runtime_error("WinHttpConnect falhou.");
            }

            HINTERNET request = WinHttpOpenRequest(
                connection, L"GET", path, nullptr,
                WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);

            if (!request) {
                WinHttpCloseHandle(connection);
                WinHttpCloseHandle(session);
                throw std::runtime_error("WinHttpOpenRequest falhou.");
            }

            const wchar_t* headers =
                L"User-Agent: DexterOffsetUpdater/1.0\r\nAccept: application/json\r\n";

            const BOOL sent = WinHttpSendRequest(
                request, headers, static_cast<DWORD>(-1L),
                WINHTTP_NO_REQUEST_DATA, 0, 0, 0);

            if (!sent || !WinHttpReceiveResponse(request, nullptr)) {
                const DWORD error = GetLastError();
                WinHttpCloseHandle(request);
                WinHttpCloseHandle(connection);
                WinHttpCloseHandle(session);
                throw std::runtime_error("Falha HTTP; erro " + std::to_string(error) + ".");
            }

            DWORD status = 0;
            DWORD status_size = sizeof(status);
            WinHttpQueryHeaders(
                request,
                WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                WINHTTP_HEADER_NAME_BY_INDEX,
                &status, &status_size, WINHTTP_NO_HEADER_INDEX);

            if (status != 200) {
                WinHttpCloseHandle(request);
                WinHttpCloseHandle(connection);
                WinHttpCloseHandle(session);
                throw std::runtime_error("GitHub retornou HTTP " + std::to_string(status) + ".");
            }

            std::string body;
            for (;;) {
                DWORD available = 0;
                if (!WinHttpQueryDataAvailable(request, &available) || !available)
                    break;

                std::string chunk(available, '\0');
                DWORD downloaded = 0;
                if (!WinHttpReadData(request, chunk.data(), available, &downloaded))
                    break;

                chunk.resize(downloaded);
                body += chunk;

                if (body.size() > 8 * 1024 * 1024)
                    throw std::runtime_error("Resposta JSON excedeu 8 MB.");
            }

            WinHttpCloseHandle(request);
            WinHttpCloseHandle(connection);
            WinHttpCloseHandle(session);

            if (body.empty())
                throw std::runtime_error("Resposta vazia do GitHub.");

            return body;
        }

        std::ptrdiff_t Field(const json& classes, const char* class_name, const char* field_name) {
            if (!classes.contains(class_name))
                throw std::runtime_error(std::string("Classe ausente: ") + class_name);

            const json& entry = classes.at(class_name);
            if (!entry.contains("fields") || !entry.at("fields").contains(field_name)) {
                throw std::runtime_error(
                    std::string("Campo ausente: ") + class_name + "::" + field_name);
            }

            const json& value = entry.at("fields").at(field_name);
            if (!value.is_number_integer())
                throw std::runtime_error(std::string("Offset nao inteiro: ") + field_name);

            return value.get<std::ptrdiff_t>();
        }

        std::ptrdiff_t Global(const json& offsets, const char* module_name, const char* field_name) {
            if (!offsets.contains(module_name) || !offsets.at(module_name).contains(field_name)) {
                throw std::runtime_error(
                    std::string("Offset global ausente: ") + module_name + "::" + field_name);
            }
            return offsets.at(module_name).at(field_name).get<std::ptrdiff_t>();
        }

        void AtomicWrite(const fs::path& destination, const json& data) {
            fs::path temporary = destination;
            temporary += ".tmp";

            {
                std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
                if (!file)
                    throw std::runtime_error("Nao foi possivel criar offsets.json.tmp.");

                file << data.dump(4);
                file.flush();
                if (!file)
                    throw std::runtime_error("Falha ao gravar offsets.json.tmp.");
            }

            if (!MoveFileExW(
                temporary.wstring().c_str(),
                destination.wstring().c_str(),
                MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
                DeleteFileW(temporary.wstring().c_str());
                throw std::runtime_error(
                    "Falha ao substituir offsets.json; erro " +
                    std::to_string(GetLastError()) + ".");
            }
        }

    } // namespace

    Result UpdateAndApply(const std::string& output_path) {
        Result result{};

        try {
            const json info = json::parse(
                Download(L"/a2x/cs2-dumper/main/output/info.json"));
            const json remote_offsets = json::parse(
                Download(L"/a2x/cs2-dumper/main/output/offsets.json"));
            const json client = json::parse(
                Download(L"/a2x/cs2-dumper/main/output/client_dll.json"));

            const json& classes = client.at("client.dll").at("classes");

            Dexter::Offsets parsed{};
            parsed.build_number = info.at("build_number").get<int>();

            parsed.dwBuildNumber =
                Global(remote_offsets, "engine2.dll", "dwBuildNumber");
            parsed.dwLocalPlayerController =
                Global(remote_offsets, "client.dll", "dwLocalPlayerController");
            parsed.dwEntityList =
                Global(remote_offsets, "client.dll", "dwEntityList");
            parsed.dwViewMatrix =
                Global(remote_offsets, "client.dll", "dwViewMatrix");
            parsed.dwPlantedC4 =
                Global(remote_offsets, "client.dll", "dwPlantedC4");

            parsed.m_hPlayerPawn =
                Field(classes, "CCSPlayerController", "m_hPlayerPawn");
            parsed.m_iszPlayerName =
                Field(classes, "CBasePlayerController", "m_iszPlayerName");
            parsed.m_iHealth =
                Field(classes, "C_BaseEntity", "m_iHealth");
            parsed.m_iTeamNum =
                Field(classes, "C_BaseEntity", "m_iTeamNum");
            parsed.m_ArmorValue =
                Field(classes, "C_CSPlayerPawn", "m_ArmorValue");
            parsed.m_pGameSceneNode =
                Field(classes, "C_BaseEntity", "m_pGameSceneNode");
            parsed.m_vecAbsOrigin =
                Field(classes, "CGameSceneNode", "m_vecAbsOrigin");
            parsed.m_vOldOrigin =
                Field(classes, "C_BasePlayerPawn", "m_vOldOrigin");
            parsed.m_modelState =
                Field(classes, "CSkeletonInstance", "m_modelState");
            parsed.m_pInGameMoneyServices =
                Field(classes, "CCSPlayerController", "m_pInGameMoneyServices");
            parsed.m_iAccount =
                Field(classes, "CCSPlayerController_InGameMoneyServices", "m_iAccount");
            parsed.m_bIsDefusing =
                Field(classes, "C_CSPlayerPawn", "m_bIsDefusing");
            parsed.m_flFlashOverlayAlpha =
                Field(classes, "C_CSPlayerPawnBase", "m_flFlashOverlayAlpha");
            parsed.m_pWeaponServices =
                Field(classes, "C_BasePlayerPawn", "m_pWeaponServices");
            parsed.m_hActiveWeapon =
                Field(classes, "CPlayer_WeaponServices", "m_hActiveWeapon");
            parsed.m_AttributeManager =
                Field(classes, "C_EconEntity", "m_AttributeManager");
            parsed.m_Item =
                Field(classes, "C_AttributeContainer", "m_Item");
            parsed.m_iItemDefinitionIndex =
                Field(classes, "C_EconItemView", "m_iItemDefinitionIndex");

            if (!Dexter::ApplyOffsets(parsed))
                throw std::runtime_error("Offsets baixados nao passaram na validacao interna.");

            const json output{
                { "build_number", parsed.build_number },
                { "dwBuildNumber", parsed.dwBuildNumber },
                { "dwLocalPlayerController", parsed.dwLocalPlayerController },
                { "dwEntityList", parsed.dwEntityList },
                { "dwViewMatrix", parsed.dwViewMatrix },
                { "dwPlantedC4", parsed.dwPlantedC4 },
                { "m_hPlayerPawn", parsed.m_hPlayerPawn },
                { "m_iszPlayerName", parsed.m_iszPlayerName },
                { "m_iHealth", parsed.m_iHealth },
                { "m_iTeamNum", parsed.m_iTeamNum },
                { "m_ArmorValue", parsed.m_ArmorValue },
                { "m_pGameSceneNode", parsed.m_pGameSceneNode },
                { "m_vecAbsOrigin", parsed.m_vecAbsOrigin },
                { "m_vOldOrigin", parsed.m_vOldOrigin },
                { "m_modelState", parsed.m_modelState },
                { "m_pInGameMoneyServices", parsed.m_pInGameMoneyServices },
                { "m_iAccount", parsed.m_iAccount },
                { "m_bIsDefusing", parsed.m_bIsDefusing },
                { "m_flFlashOverlayAlpha", parsed.m_flFlashOverlayAlpha },
                { "m_pWeaponServices", parsed.m_pWeaponServices },
                { "m_hActiveWeapon", parsed.m_hActiveWeapon },
                { "m_AttributeManager", parsed.m_AttributeManager },
                { "m_Item", parsed.m_Item },
                { "m_iItemDefinitionIndex", parsed.m_iItemDefinitionIndex }
            };

            AtomicWrite(fs::absolute(output_path), output);

            result.success = true;
            result.build_number = parsed.build_number;
            result.message = "Offsets do build " + std::to_string(parsed.build_number) +
                " baixados, aplicados e salvos.";
            return result;
        }
        catch (const std::exception& error) {
            result.success = false;
            result.message = error.what();
            return result;
        }
    }

} // namespace OffsetUpdater