// SpeedForce - the picture of the game's own window, on the graphics card.
//
// Only this one window: never the desktop, never another program that lies before the game, and not the mod's own overlay either
// (it is a window of its own), so nothing feeds back into itself. The pictures stay on the graphics card, are used for the one
// picture of the vibration and are stored nowhere; not vibrating, the capture is closed.
#include "wincap.h"

#include <dwmapi.h>
#include <dxgi1_2.h>
#include <roapi.h>
#include <windows.graphics.capture.h>
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>
#include <wrl/client.h>
#include <wrl/wrappers/corewrappers.h>

#include <cstdio>

#pragma comment(lib, "runtimeobject.lib")
#pragma comment(lib, "dwmapi.lib")

namespace sf {
void log(const char* fmt, ...);
}
namespace sf::gfx::wincap {
using Microsoft::WRL::ComPtr;
using Microsoft::WRL::Wrappers::HStringReference;
namespace wc = ABI::Windows::Graphics::Capture;
namespace wd = ABI::Windows::Graphics::DirectX;
namespace {
ComPtr<wc::IGraphicsCaptureItem> g_item;
ComPtr<wc::IDirect3D11CaptureFramePool> g_pool;
ComPtr<wc::IGraphicsCaptureSession> g_session;
ComPtr<wc::IDirect3D11CaptureFrame> g_frame;
HWND g_wnd = nullptr;
ABI::Windows::Graphics::SizeInt32 g_size{};
double g_retry = 0;
int g_fails = 0, g_frames = 0;
char g_state[96] = "off";

template <class T>
void shut(ComPtr<T>& p) {
    ComPtr<ABI::Windows::Foundation::IClosable> c;
    if (p && SUCCEEDED(p.As(&c))) c->Close();
    p.Reset();
}
bool fail(const char* what, HRESULT hr) {
    if (g_fails++ < 3) log("wincap: %s (%08lx): doubles of light instead", what, hr);
    snprintf(g_state, sizeof g_state, "%s (%08lx)", what, hr);
    close();
    return false;
}
bool open(ID3D11Device* dev, HWND wnd) {
    close();
    ComPtr<IGraphicsCaptureItemInterop> make;
    HRESULT hr = RoGetActivationFactory(HStringReference(RuntimeClass_Windows_Graphics_Capture_GraphicsCaptureItem).Get(), IID_PPV_ARGS(&make));
    if (FAILED(hr)) return fail("no window capture in this Windows", hr);
    if (FAILED(hr = make->CreateForWindow(wnd, IID_PPV_ARGS(&g_item)))) return fail("the game's window is not to be had", hr);
    if (FAILED(hr = g_item->get_Size(&g_size)) || g_size.Width < 32 || g_size.Height < 32) return fail("the game's window has no size", hr);
    ComPtr<ID3D10Multithread> mt;  // the pictures arrive on another thread
    if (SUCCEEDED(dev->QueryInterface(IID_PPV_ARGS(&mt)))) mt->SetMultithreadProtected(TRUE);
    ComPtr<IDXGIDevice> dx;
    ComPtr<IInspectable> in;
    ComPtr<wd::Direct3D11::IDirect3DDevice> rt;
    if (FAILED(hr = dev->QueryInterface(IID_PPV_ARGS(&dx))) || FAILED(hr = CreateDirect3D11DeviceFromDXGIDevice(dx.Get(), &in)) || FAILED(hr = in.As(&rt))) return fail("no device for it", hr);
    ComPtr<wc::IDirect3D11CaptureFramePoolStatics2> pools;
    hr = RoGetActivationFactory(HStringReference(RuntimeClass_Windows_Graphics_Capture_Direct3D11CaptureFramePool).Get(), IID_PPV_ARGS(&pools));
    if (FAILED(hr) || FAILED(hr = pools->CreateFreeThreaded(rt.Get(), wd::DirectXPixelFormat_B8G8R8A8UIntNormalized, 2, g_size, &g_pool))) return fail("no pictures for it", hr);
    if (FAILED(hr = g_pool->CreateCaptureSession(g_item.Get(), &g_session))) return fail("no session", hr);
    ComPtr<wc::IGraphicsCaptureSession2> s2;
    if (SUCCEEDED(g_session.As(&s2))) s2->put_IsCursorCaptureEnabled(FALSE);
    // Windows draws a yellow frame round a captured window unless told not to; with one the effect would look worse than without.
    ComPtr<wc::IGraphicsCaptureSession3> s3;
    boolean frame = TRUE;
    if (SUCCEEDED(g_session.As(&s3))) s3->put_IsBorderRequired(FALSE), s3->get_IsBorderRequired(&frame);
    if (frame) return fail("Windows insists on a frame round the window", S_FALSE);
    if (FAILED(hr = g_session->StartCapture())) return fail("it does not start", hr);
    g_wnd = wnd, g_frames = 0;
    return true;
}
}  // namespace

bool take(ID3D11Device* dev, HWND wnd, double t, ID3D11Texture2D** tex, POINT* at) {
    if (!wnd || t < g_retry) return false;
    if ((!g_session || wnd != g_wnd) && !open(dev, wnd)) return g_retry = t + 5.0, false;
    ComPtr<wc::IDirect3D11CaptureFrame> f, next;
    while (SUCCEEDED(g_pool->TryGetNextFrame(&next)) && next) {  // the newest one
        shut(f);
        f = next, next.Reset();
    }
    if (!f) return false;
    ABI::Windows::Graphics::SizeInt32 size{};
    if (SUCCEEDED(f->get_ContentSize(&size)) && (size.Width != g_size.Width || size.Height != g_size.Height)) {  // the window changed
        shut(f);
        close();
        return false;
    }
    ComPtr<wd::Direct3D11::IDirect3DSurface> surf;
    ComPtr<Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess> way;
    if (FAILED(f->get_Surface(&surf)) || FAILED(surf.As(&way)) || FAILED(way->GetInterface(IID_PPV_ARGS(tex)))) return shut(f), false;
    RECT whole{};
    POINT in{0, 0};
    if (FAILED(DwmGetWindowAttribute(wnd, DWMWA_EXTENDED_FRAME_BOUNDS, &whole, sizeof whole))) GetWindowRect(wnd, &whole);
    ClientToScreen(wnd, &in);
    at->x = in.x - whole.left, at->y = in.y - whole.top;
    g_frame = f;
    if (g_frames++ == 0) log("wincap: the game's window, %d x %d, its inside at %ld %ld", size.Width, size.Height, at->x, at->y);
    snprintf(g_state, sizeof g_state, "%d pictures of the game's window", g_frames);
    return true;
}
void done() { shut(g_frame); }
void close() {
    shut(g_frame), shut(g_session), shut(g_pool);
    g_item.Reset();
    g_wnd = nullptr;
}
bool isOpen() { return g_session != nullptr; }
const char* state() { return g_state; }
}  // namespace sf::gfx::wincap
