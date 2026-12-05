// Captures one window with Windows Graphics Capture: the API behind OBS "Window Capture" with the
// "Windows 10 (1903 and up)" / "Automatic" methods. Saves the frame as a 32-bit BMP and prints what
// OBS would get: the size, the corner colour, whether the avatar (centre) is visible, and how many
// pixels carry transparency.
// Build (VS developer prompt): cl /std:c++20 /EHsc /O2 wgc_capture.cpp d3d11.lib dxgi.lib windowsapp.lib user32.lib
// Usage: wgc_capture.exe "<window title>" out.bmp
#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <thread>
#include <vector>

using namespace winrt::Windows::Graphics::Capture;
using winrt::Windows::Graphics::DirectX::DirectXPixelFormat;
using winrt::Windows::Graphics::DirectX::Direct3D11::IDirect3DDevice;

namespace {

constexpr int kFramesToSkip = 5;          // let the first frames settle
constexpr auto kTimeout = std::chrono::seconds(5);
constexpr int kAvatarThreshold = 60;      // summed RGB difference from the corner colour

void writeBmp(const char *path, int w, int h, const std::vector<unsigned char> &bgra)
{
    BITMAPFILEHEADER fh{};
    BITMAPINFOHEADER ih{};
    ih.biSize = sizeof(ih);
    ih.biWidth = w;
    ih.biHeight = -h; // top-down
    ih.biPlanes = 1;
    ih.biBitCount = 32;
    ih.biCompression = BI_RGB;
    fh.bfType = 0x4D42;
    fh.bfOffBits = sizeof(fh) + sizeof(ih);
    fh.bfSize = fh.bfOffBits + static_cast<DWORD>(bgra.size());
    std::ofstream f(path, std::ios::binary);
    f.write(reinterpret_cast<const char *>(&fh), sizeof(fh));
    f.write(reinterpret_cast<const char *>(&ih), sizeof(ih));
    f.write(reinterpret_cast<const char *>(bgra.data()), static_cast<std::streamsize>(bgra.size()));
}

} // namespace

int wmain(int argc, wchar_t **argv)
{
    if (argc < 3) {
        std::fprintf(stderr, "usage: wgc_capture \"<window title>\" out.bmp\n");
        return 2;
    }
    winrt::init_apartment(winrt::apartment_type::multi_threaded);
    HWND hwnd = FindWindowW(nullptr, argv[1]);
    if (!hwnd) {
        std::fprintf(stderr, "window not found\n");
        return 2;
    }
    char outPath[MAX_PATH];
    std::wcstombs(outPath, argv[2], MAX_PATH);

    winrt::com_ptr<ID3D11Device> device;
    winrt::com_ptr<ID3D11DeviceContext> context;
    winrt::check_hresult(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0,
                                           D3D11_SDK_VERSION, device.put(), nullptr, context.put()));
    winrt::com_ptr<::IInspectable> inspectable;
    winrt::check_hresult(CreateDirect3D11DeviceFromDXGIDevice(device.as<IDXGIDevice>().get(), inspectable.put()));
    const IDirect3DDevice d3d = inspectable.as<IDirect3DDevice>();

    auto interop = winrt::get_activation_factory<GraphicsCaptureItem, IGraphicsCaptureItemInterop>();
    GraphicsCaptureItem item{nullptr};
    winrt::check_hresult(interop->CreateForWindow(hwnd, winrt::guid_of<GraphicsCaptureItem>(), winrt::put_abi(item)));
    auto pool = Direct3D11CaptureFramePool::CreateFreeThreaded(d3d, DirectXPixelFormat::B8G8R8A8UIntNormalized, 2, item.Size());
    auto session = pool.CreateCaptureSession(item);
    try { session.IsCursorCaptureEnabled(false); } catch (...) {}
    try { session.IsBorderRequired(false); } catch (...) {}
    session.StartCapture();

    Direct3D11CaptureFrame frame{nullptr};
    int seen = 0;
    const auto deadline = std::chrono::steady_clock::now() + kTimeout;
    while (std::chrono::steady_clock::now() < deadline) {
        if (auto f = pool.TryGetNextFrame()) {
            frame = f;
            if (++seen > kFramesToSkip)
                break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    if (!frame) {
        std::printf("frames: 0 (Windows delivered no frame for this window)\n");
        return 1;
    }

    auto access = frame.Surface().as<::Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess>();
    winrt::com_ptr<ID3D11Texture2D> texture;
    winrt::check_hresult(access->GetInterface(winrt::guid_of<ID3D11Texture2D>(), texture.put_void()));
    D3D11_TEXTURE2D_DESC desc{};
    texture->GetDesc(&desc);
    desc.Usage = D3D11_USAGE_STAGING;
    desc.BindFlags = 0;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    desc.MiscFlags = 0;
    winrt::com_ptr<ID3D11Texture2D> staging;
    winrt::check_hresult(device->CreateTexture2D(&desc, nullptr, staging.put()));
    context->CopyResource(staging.get(), texture.get());
    D3D11_MAPPED_SUBRESOURCE mapped{};
    winrt::check_hresult(context->Map(staging.get(), 0, D3D11_MAP_READ, 0, &mapped));
    const int w = static_cast<int>(desc.Width);
    const int h = static_cast<int>(desc.Height);
    std::vector<unsigned char> bgra(static_cast<size_t>(w) * h * 4);
    for (int y = 0; y < h; ++y)
        std::memcpy(&bgra[static_cast<size_t>(y) * w * 4], static_cast<unsigned char *>(mapped.pData) + static_cast<size_t>(y) * mapped.RowPitch,
                    static_cast<size_t>(w) * 4);
    context->Unmap(staging.get(), 0);
    session.Close();
    pool.Close();

    auto px = [&](int x, int y) { return &bgra[(static_cast<size_t>(y) * w + x) * 4]; };
    const unsigned char *corner = px(4, 4);
    int differ = 0, samples = 0, translucent = 0;
    for (int y = h / 5; y < h * 4 / 5; y += 4) {
        const unsigned char *p = px(w / 2, y);
        ++samples;
        if (std::abs(p[0] - corner[0]) + std::abs(p[1] - corner[1]) + std::abs(p[2] - corner[2]) > kAvatarThreshold)
            ++differ;
    }
    for (size_t i = 3; i < bgra.size(); i += 4)
        translucent += bgra[i] < 255 ? 1 : 0;
    std::printf("frames: %d, size %dx%d, corner BGRA %d,%d,%d,%d, avatar visible: %s, pixels with alpha < 255: %.1f%%\n", seen, w, h,
                corner[0], corner[1], corner[2], corner[3], differ > samples * 3 / 10 ? "yes" : "no",
                100.0 * translucent / (static_cast<double>(w) * h));
    writeBmp(outPath, w, h, bgra);
    return 0;
}
