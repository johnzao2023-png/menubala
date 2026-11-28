// language: C++, file: menu.h, target: Windows 10/11 x64, MSVC
#pragma once

struct ID3D11Device;

namespace ViperCode {

    void InitStyle();
    void InitAssets(ID3D11Device* device);
    void Render();
    void PollInput();

    void GetWindowState(bool& menu_visible, bool& overlay_enabled);

} // namespace ViperCode