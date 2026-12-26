// Optional Windows Graphics Capture integration test. Requires an interactive
// Windows session, D3D11 and Windows en-US OCR. Only the test HWND is captured.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "prompt.cpp"

namespace {
constexpr int width = 1600, height = 1440;
int example;
LRESULT CALLBACK paint(HWND window, UINT msg, WPARAM w, LPARAM l) {
    if (msg != WM_PAINT) return DefWindowProcW(window,msg,w,l);
    PAINTSTRUCT ps{};
    HDC dc = BeginPaint(window,&ps);
    HBRUSH bg = CreateSolidBrush(RGB(82,87,88));
    FillRect(dc,&ps.rcPaint,bg);
    DeleteObject(bg);
    auto font = CreateFontW(-33,0,0,0,FW_BOLD,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,DEFAULT_PITCH,L"Arial Narrow");
    auto old = SelectObject(dc,font);
    SetBkMode(dc,TRANSPARENT);
    SetTextColor(dc, RGB(253,253,253));
    TextOutW(dc,811,768,example==11 ? L"F" : L"Y",1);
    TextOutW(dc,852,768,example==11 ? L"TURN ON" : L"TURN OFF",example==11 ? 7 : 8);
    TextOutW(dc,1201,example==0 ? 828 : 768,L"TV",2);
    SelectObject(dc,old);
    DeleteObject(font);
    EndPaint(window,&ps);
    return 0;
}

bool run(const OcrEngine& engine, Device& gpu, HWND own, int expected) {
    DWORD pid=0;
    if (!GetWindowThreadProcessId(own,&pid) || pid!=GetCurrentProcessId()) return false;
    example=expected;
    if (!RedrawWindow(own,nullptr,nullptr,RDW_INVALIDATE|RDW_UPDATENOW)) return false;
    std::puts("Synthetic prompt drawn");
    auto factory = winrt::get_activation_factory<capture::GraphicsCaptureItem,IGraphicsCaptureItemInterop>();
    capture::GraphicsCaptureItem item{nullptr};
    winrt::check_hresult(factory->CreateForWindow(own, winrt::guid_of<capture::GraphicsCaptureItem>(),
        winrt::put_abi(item)));
    auto size=item.Size();
    std::puts("Capture item created");
    auto pool=capture::Direct3D11CaptureFramePool::CreateFreeThreaded(gpu.projected,
        dx::DirectXPixelFormat::B8G8R8A8UIntNormalized,2,size);
    auto session=pool.CreateCaptureSession(item);
    std::puts("Capture session created");
    session.StartCapture();
    const auto start=GetTickCount64();
    auto valid=[&] { return GetTickCount64()-start < 2500; };
    int result=-1;
    unsigned frames=0;
    while (valid()) {
        MSG msg{};
        while (PeekMessageW(&msg,own,0,0,PM_REMOVE)) DispatchMessageW(&msg);
        auto frame=pool.TryGetNextFrame();
        if (!frame) { Sleep(12); continue; }
        ++frames;
        auto image=gpu.crop(frame,static_cast<UINT>(size.Width),static_cast<UINT>(size.Height));
        frame.Close();
        auto white=std::count_if(image.bgra.begin(),image.bgra.end(),[](auto p) {
            return (p & 255) > 178 && ((p >> 8) & 255) > 178 && ((p >> 16) & 255) > 178;
        });
        if (frames == 1) std::printf("Bright pixels in synthetic crop %lld\n", static_cast<long long>(white));
        if (white < 180) { Sleep(10); continue; }
        result=readPrompt(engine,image,true,valid);
        if (!result) result=readPrompt(engine,image,false,valid);
        if (result==expected || expected==0) break;
    }
    session.Close();
    pool.Close();
    std::printf("Capture %d x %d: %u frames, %llu ms, result %d, expected %d\n",
        size.Width,size.Height,frames,GetTickCount64()-start,result,expected);
    return result==expected;
}
}
int wmain() try {
    setvbuf(stdout, nullptr, _IONBF, 0);
    std::puts("Initializing test");
    winrt::init_apartment(winrt::apartment_type::multi_threaded);
    if (!capture::GraphicsCaptureSession::IsSupported()) {
        std::puts("Windows Graphics Capture unavailable"); return 2;
    }
    auto engine=english();
    std::puts("Capture and OCR available");
    if (!engine) return 3;
    Device gpu;
    std::puts("D3D11 device created");
    WNDCLASSW wc{};
    wc.lpfnWndProc=paint;
    wc.hInstance=GetModuleHandleW(nullptr);
    wc.lpszClassName=L"Plex6OwnedCaptureFixture";
    if (!RegisterClassW(&wc)) return 4;
    // Keep the test window at the bottom of the z-order without activating it.
    auto own=CreateWindowExW(0,wc.lpszClassName,L"Plex6 capture test",WS_POPUP,
        -width/2+16,-height/2+16,width,height,nullptr,nullptr,wc.hInstance,nullptr);
    if (!own) return 5;
    SetWindowPos(own,HWND_BOTTOM,0,0,0,0,SWP_NOACTIVATE|SWP_SHOWWINDOW|SWP_NOMOVE|SWP_NOSIZE);
    Sleep(100);
    bool ok=run(engine,gpu,own,10) && run(engine,gpu,own,11) && run(engine,gpu,own,0);
    DestroyWindow(own);
    if (ok) std::puts("PASS owned-window capture, central crop, TURN OFF / TURN ON and split-row rejection");
    return ok ? 0 : 1;
} catch (const winrt::hresult_error& e) {
    std::fwprintf(stderr,L"WinRT error %08X %ls\n",static_cast<unsigned>(e.code().value),e.message().c_str());
    return 6;
}
