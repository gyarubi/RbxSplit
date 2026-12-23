// Direct3D 11 output for ImGui, and a self-capture used to check the UI
#pragma once
#include <d3d11.h>
#include <filesystem>
#include <fstream>
#include <string>

namespace gfx {
inline ID3D11Device* dev; inline ID3D11DeviceContext* ctx; inline IDXGISwapChain* swap; inline ID3D11RenderTargetView* rtv;
inline UINT newW, newH; // size waiting to be applied

inline void makeTarget() {
    ID3D11Texture2D* t = nullptr;
    if (SUCCEEDED(swap->GetBuffer(0, IID_PPV_ARGS(&t)))) { dev->CreateRenderTargetView(t, nullptr, &rtv); t->Release(); }
}
inline void dropTarget() { if (rtv) { rtv->Release(); rtv = nullptr; } }
inline bool init(HWND h) {
    DXGI_SWAP_CHAIN_DESC d{};
    d.BufferCount = 2; d.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM; d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    d.OutputWindow = h; d.SampleDesc.Count = 1; d.Windowed = TRUE; d.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
    const D3D_FEATURE_LEVEL lv[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0};
    D3D_FEATURE_LEVEL got;
    for (auto type : {D3D_DRIVER_TYPE_HARDWARE, D3D_DRIVER_TYPE_WARP})
        if (SUCCEEDED(D3D11CreateDeviceAndSwapChain(nullptr, type, nullptr, 0, lv, 2, D3D11_SDK_VERSION, &d, &swap, &dev, &got, &ctx))) { makeTarget(); return rtv != nullptr; }
    return false;
}
// 화면 확인용: 자기 창의 그림만 BMP로 저장한다.
inline bool saveShot(const std::filesystem::path& p) {
    ID3D11Texture2D *bb = nullptr, *st = nullptr;
    if (FAILED(swap->GetBuffer(0, IID_PPV_ARGS(&bb)))) return false;
    D3D11_TEXTURE2D_DESC d; bb->GetDesc(&d);
    d.Usage = D3D11_USAGE_STAGING; d.BindFlags = 0; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ; d.MiscFlags = 0;
    bool ok = false; D3D11_MAPPED_SUBRESOURCE m;
    if (SUCCEEDED(dev->CreateTexture2D(&d, nullptr, &st))) {
        ctx->CopyResource(st, bb);
        if (SUCCEEDED(ctx->Map(st, 0, D3D11_MAP_READ, 0, &m))) {
            std::string px(d.Width * d.Height * 4, 0);
            for (UINT y = 0; y < d.Height; y++) for (UINT x = 0; x < d.Width; x++) {
                auto* s = (unsigned char*)m.pData + y * m.RowPitch + x * 4; auto* o = (unsigned char*)px.data() + (y * d.Width + x) * 4;
                o[0] = s[2]; o[1] = s[1]; o[2] = s[0]; o[3] = 255;
            }
            ctx->Unmap(st, 0);
            BITMAPFILEHEADER fh{}; BITMAPINFOHEADER ih{};
            fh.bfType = 0x4D42; fh.bfOffBits = sizeof fh + sizeof ih; fh.bfSize = (DWORD)(fh.bfOffBits + px.size());
            ih.biSize = sizeof ih; ih.biWidth = (LONG)d.Width; ih.biHeight = -(LONG)d.Height; ih.biPlanes = 1; ih.biBitCount = 32;
            std::ofstream f(p, std::ios::binary);
            f.write((char*)&fh, sizeof fh).write((char*)&ih, sizeof ih).write(px.data(), (std::streamsize)px.size());
            ok = (bool)f;
        }
        st->Release();
    }
    bb->Release();
    return ok;
}
inline void applyResize() {
    if (!newW || !newH) return;
    dropTarget();
    swap->ResizeBuffers(0, newW, newH, DXGI_FORMAT_UNKNOWN, 0);
    newW = newH = 0;
    makeTarget();
}
inline void clear() {
    const float black[4] = {0, 0, 0, 1};
    ctx->OMSetRenderTargets(1, &rtv, nullptr);
    ctx->ClearRenderTargetView(rtv, black);
}
inline void shutdown() { dropTarget(); swap->Release(); ctx->Release(); dev->Release(); }
} // namespace gfx