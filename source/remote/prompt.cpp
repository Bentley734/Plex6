// Plex6, Windows TV prompt reader. No keyboard/controller output, writes or network.
// Exit 10 = game offers TURN OFF ... TV, 11 = TURN ON ... TV, 0 = unknown.
// SPDX-License-Identifier: GPL-3.0-or-later
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shlobj.h>
#include <d3d11.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Globalization.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>
#include <winrt/Windows.Graphics.Imaging.h>
#include <winrt/Windows.Media.Ocr.h>
#include <winrt/Windows.Storage.Streams.h>
#include <winrt/Windows.System.Diagnostics.h>
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace capture = winrt::Windows::Graphics::Capture;
namespace dx = winrt::Windows::Graphics::DirectX;
namespace imaging = winrt::Windows::Graphics::Imaging;
using winrt::Windows::Media::Ocr::OcrEngine;
using winrt::Windows::System::Diagnostics::ProcessDiagnosticInfo;
using winrt::com_ptr;

namespace {
constexpr int turnOff = 10, turnOn = 11;
DWORD decimalPid(std::wstring_view s) {
    if (s.empty() || s.size() > 10 || s.front() == L'0') return 0;
    uint64_t pid = 0;
    for (wchar_t c : s) {
        if (c < L'0' || c > L'9') return 0;
        pid = pid * 10 + static_cast<unsigned>(c - L'0');
    }
    return pid > MAXDWORD ? 0 : static_cast<DWORD>(pid);
}
std::string_view trim(std::string_view s) {
    constexpr std::string_view whitespace = " \t\r\v\f";
    const auto start = s.find_first_not_of(whitespace);
    return start == s.npos ? std::string_view{} : s.substr(start, s.find_last_not_of(whitespace)-start+1);
}
bool permitsF(std::string_view ini) {
    if (ini.find('\0') != ini.npos) return false;
    if (ini.starts_with("\xef\xbb\xbf")) ini.remove_prefix(3);
    bool found = false, enabled = false;
    while (!ini.empty()) {
        const auto end = ini.find('\n');
        auto line = ini.substr(0, end);
        ini.remove_prefix(end == ini.npos ? ini.size() : end+1);
        line = line.substr(0, line.find_first_of("#;"));
        line = line.substr(0, line.find("//"));
        const auto eq = line.find('=');
        if (eq == line.npos) continue;
        std::string key{trim(line.substr(0, eq))};
        for (auto& c : key) if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
        const auto value = trim(line.substr(eq+1));
        if (key == "Y") {
            if (found || (value != "F" && value != "f")) return false;
            found = true;
        } else if (key == "ENABLED") {
            if (enabled || value != "1") return false;
            enabled = true;
        }
    }
    // Vodka Continued defaults to enabled when the optional key is absent.
    return found;
}

struct Word {
    std::wstring text;
    float x, y, width, height;
    float mid() const { return y + height * .5f; }
    float end() const { return x + width; }
};
bool sameRow(const Word& a, const Word& b) {
    const float h = (a.height + b.height) * .5f;
    return std::abs(a.mid() - b.mid()) <= .45f * h &&
           std::min(a.height, b.height) >= .48f * std::max(a.height, b.height);
}

// Windows OCR often splits the right-aligned TV label into a separate line.
// Compare word bounds in the same frame. Never combine evidence across frames.
int classify(const std::vector<Word>& words, float screenHeight) {
    if (words.size() > 96 || screenHeight <= 0) return 0;
    int answer = 0;
    for (const Word& label : words) {
        if (label.text != L"TV" || label.height < .008f * screenHeight ||
            label.height > .035f * screenHeight || label.width < .45f * label.height ||
            label.width > 3.0f * label.height) continue;
        std::vector<const Word*> row;
        for (const Word& w : words) {
            if (sameRow(w, label)) row.push_back(&w);
        }
        std::sort(row.begin(), row.end(), [](auto a, auto b) { return a->x < b->x; });
        if (row.size() < 2 || row.back() != &label) continue;
        const Word& last = *row[row.size()-2];
        const float h = (last.height + label.height) * .5f;
        const float gap = label.x - last.end();
        // A right-aligned target with clear whitespace between the two columns.
        if (gap < .8f * h || gap > 16.f * h || gap > .22f * screenHeight) continue;
        // The en-US engine reads a circled Y as @ on some backdrops.
        const bool roundIcon = (row[0]->text == L"@" || row[0]->text == L"\u24CE") &&
            row[0]->width >= row[0]->height * .65f && row[0]->width <= row[0]->height * 1.9f;
        const bool glyph = row[0]->text == L"Y" || row[0]->text == L"F" || roundIcon;
        const size_t start = glyph ? 1 : 0;
        if (start + 1 >= row.size()) continue;
        const Word& first = *row[start];
        if (glyph && first.x - row[0]->end() > 2.2f * h) continue;
        if (last.end() - first.x > .17f * screenHeight || !sameRow(first, last)) continue;
        int action = 0;
        if (row.size() == start + 3 && first.text == L"TURN" &&
            last.x >= first.end() - .20f * h && last.x <= first.end() + 1.3f * h) {
            if (last.text == L"OFF") action = turnOff;
            if (last.text == L"ON") action = turnOn;
        } else if (row.size() == start + 2) {
            if (first.text == L"TURNOFF") action = turnOff;
            if (first.text == L"TURNON") action = turnOn;
        }
        if (!action) continue;
        if (answer && answer != action) return 0;
        answer = action;
    }
    return answer;
}

OcrEngine english() {
    const winrt::Windows::Globalization::Language locale{L"en-US"};
    return OcrEngine::TryCreateFromLanguage(locale);
}

struct Crop {
    unsigned width, height, screenHeight;
    std::vector<uint32_t> bgra;
};

// Invert the bright outlined lettering for dark-on-light recognition. The
// second pass discards nonwhite scenery. Only the cropped pixels reach OCR.
imaging::SoftwareBitmap prepare(const Crop& image, bool binary, unsigned scale) {
    // Widen condensed letters for the thresholded pass. This helps preserve the
    // short TV label, which the system engine can otherwise omit altogether.
    const unsigned scaleX = binary ? scale + scale/2 : scale;
    const uint32_t width = image.width * scaleX, height = image.height * scale;
    winrt::Windows::Storage::Streams::Buffer buffer{width * height};
    buffer.Length(width * height);
    auto* out = buffer.data();
    for (unsigned y = 0; y < height; ++y) {
        const auto* src = image.bgra.data() + (y / scale) * image.width;
        for (unsigned x = 0; x < width; ++x) {
            const auto v = src[x / scaleX];
            const unsigned b = v & 255, g = (v >> 8) & 255, r = (v >> 16) & 255;
            const auto shade = binary ? (std::min({b,g,r}) >= 175 ? 0u : 255u) :
                255u - ((77u*r + 150u*g + 29u*b) >> 8);
            *out++ = static_cast<uint8_t>(shade);
        }
    }
    return imaging::SoftwareBitmap::CreateCopyFromBuffer(buffer, imaging::BitmapPixelFormat::Gray8,
        static_cast<int>(width), static_cast<int>(height));
}

template<class Valid>
int readPrompt(const OcrEngine& engine, const Crop& image, bool binary, const Valid& valid) {
    unsigned scale = image.screenHeight <= 1000 ? 3u : (image.screenHeight <= 1800 ? 2u : 1u);
    const unsigned longest = std::max(image.width, image.height);
    const unsigned limit = OcrEngine::MaxImageDimension();
    while (scale && longest * (binary ? scale + scale/2 : scale) > limit) --scale;
    if (!scale || !valid()) return 0;
    auto pixels = prepare(image, binary, scale);
    if (!valid()) return 0;
    auto pending = engine.RecognizeAsync(pixels);
    while (pending.Status() == winrt::Windows::Foundation::AsyncStatus::Started) {
        if (!valid()) { pending.Cancel(); return 0; }
        Sleep(7);
    }
    if (!valid()) return 0;
    auto result = pending.GetResults();
    std::vector<Word> words;
    for (const auto& line : result.Lines()) {
        for (const auto& word : line.Words()) {
            const auto box = word.BoundingRect();
            std::wstring text{word.Text()};
            for (auto& c : text) if (c >= L'a' && c <= L'z') c -= L'a' - L'A';
            const float ratio = binary ? static_cast<float>(scale)/static_cast<float>(scale+scale/2) : 1.f;
            words.push_back({std::move(text), box.X * ratio, box.Y, box.Width * ratio, box.Height});
#ifdef PLEX6_PROMPT_TEST
            std::printf(" [%ls]", words.back().text.c_str());
#endif
        }
    }
    return classify(words, static_cast<float>(image.screenHeight * scale));
}

#ifndef PLEX6_PROMPT_TEST
struct CloseHandleDeleter {
    void operator()(HANDLE h) const noexcept { CloseHandle(h); }
};
using Process = std::unique_ptr<void, CloseHandleDeleter>;
bool installedParent(HANDLE process, std::wstring& runner) {
    wchar_t path[32768]{};
    DWORD length = static_cast<DWORD>(std::size(path));
    if (!QueryFullProcessImageNameW(process, 0, path, &length)) return false;
    PWSTR folder = nullptr;
    winrt::check_hresult(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_DONT_VERIFY, nullptr, &folder));
    std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> owner(folder, CoTaskMemFree);
    runner = std::wstring(folder) + L"\\vodka-continued";
    const auto expected = runner + L"\\vodka-continued.exe";
    if (CompareStringOrdinal(path, static_cast<int>(length), expected.c_str(), -1, TRUE) != CSTR_EQUAL)
        return false;
    FILETIME parent{}, self{}, end{}, kernel{}, user{};
    return GetProcessTimes(process, &parent, &end, &kernel, &user) &&
        GetProcessTimes(GetCurrentProcess(), &self, &end, &kernel, &user) &&
        CompareFileTime(&parent, &self) <= 0;
}
bool checkBinding(const std::wstring& runner) {
    const auto file = CreateFileW((runner + L"\\bindings.ini").c_str(), GENERIC_READ,
        FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    Process closeFile{file};
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(file, &info) || info.nFileSizeHigh ||
        info.nFileSizeLow == 0 || info.nFileSizeLow > 65536 ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY))) return false;
    std::string ini(info.nFileSizeLow, '\0');
    DWORD read = 0;
    return ReadFile(file, ini.data(), info.nFileSizeLow, &read, nullptr) &&
        read == info.nFileSizeLow && permitsF(ini);
}

struct Target {
    HWND window;
    DWORD pid;
    HANDLE process;
    ULONGLONG deadline;
    bool operator()() const {
        if (GetTickCount64() >= deadline || WaitForSingleObject(process,0) != WAIT_TIMEOUT ||
            !window || window != GetForegroundWindow() || !IsWindowVisible(window) || IsIconic(window))
            return false;
        DWORD owner = 0;
        if (!GetWindowThreadProcessId(window, &owner) || owner != pid) return false;
        wchar_t title[96]{};
        return GetWindowTextW(window, title, static_cast<int>(std::size(title))) > 0 &&
            std::wstring_view(title).starts_with(L"Americas | VODKA");
    }
};

struct Device {
    com_ptr<ID3D11Device> device;
    com_ptr<ID3D11DeviceContext> context;
    dx::Direct3D11::IDirect3DDevice projected{nullptr};
    Device() {
        winrt::check_hresult(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
            D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION,
            device.put(), nullptr, context.put()));
        auto dxgi = device.as<IDXGIDevice>();
        com_ptr<IInspectable> inspectable;
        winrt::check_hresult(CreateDirect3D11DeviceFromDXGIDevice(dxgi.get(), inspectable.put()));
        projected = inspectable.as<dx::Direct3D11::IDirect3DDevice>();
    }
    Crop crop(const capture::Direct3D11CaptureFrame& frame, UINT w, UINT h) const {
        const auto surface = frame.Surface().as<::Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess>();
        com_ptr<ID3D11Texture2D> texture;
        winrt::check_hresult(surface->GetInterface(__uuidof(ID3D11Texture2D), texture.put_void()));
        D3D11_TEXTURE2D_DESC desc{};
        texture->GetDesc(&desc);
        if (desc.Width < w || desc.Height < h || desc.Format != DXGI_FORMAT_B8G8R8A8_UNORM)
            throw winrt::hresult_error(E_FAIL);
        // Offsets in screen heights keep the same UI area on 16:9 and 32:9 screens.
        const UINT left = w/2 - h*9/100, right = std::min(w, w/2 + h*49/100);
        const UINT top = h*45/100, bottom = h*68/100;
        const D3D11_BOX box{left, top, 0, right, bottom, 1};
        Crop image{right-left, bottom-top, h, {}};
        image.bgra.resize(static_cast<size_t>(image.width) * image.height);
        D3D11_TEXTURE2D_DESC dst{};
        dst.Width = image.width; dst.Height = image.height;
        dst.MipLevels = 1; dst.ArraySize = 1; dst.SampleDesc.Count = 1;
        dst.Format = desc.Format; dst.Usage = D3D11_USAGE_STAGING; dst.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        com_ptr<ID3D11Texture2D> staging;
        winrt::check_hresult(device->CreateTexture2D(&dst, nullptr, staging.put()));
        context->CopySubresourceRegion(staging.get(), 0, 0, 0, 0, texture.get(), 0, &box);
        D3D11_MAPPED_SUBRESOURCE mapped{};
        winrt::check_hresult(context->Map(staging.get(), 0, D3D11_MAP_READ, 0, &mapped));
        for (unsigned y = 0; y < image.height; ++y)
            std::memcpy(image.bgra.data() + y * image.width,
                static_cast<const uint8_t*>(mapped.pData) + y * mapped.RowPitch, image.width * 4u);
        context->Unmap(staging.get(), 0);
        return image;
    }
};

int detect(DWORD pid) {
    const auto parent = ProcessDiagnosticInfo::GetForCurrentProcess().Parent();
    if (!parent || parent.ProcessId() != pid) return 0;
    Process handle{OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, pid)};
    std::wstring runner;
    if (!handle || !installedParent(handle.get(), runner)) return 0;
    const Target valid{GetForegroundWindow(), pid, handle.get(), GetTickCount64()+2500};
    if (!valid() || !capture::GraphicsCaptureSession::IsSupported()) return 0;
    const auto engine = english();
    if (!engine || !valid()) return 0;
    Device gpu;
    auto factory = winrt::get_activation_factory<capture::GraphicsCaptureItem, IGraphicsCaptureItemInterop>();
    capture::GraphicsCaptureItem item{nullptr};
    if (!valid()) return 0;
    winrt::check_hresult(factory->CreateForWindow(valid.window, winrt::guid_of<capture::GraphicsCaptureItem>(),
        winrt::put_abi(item)));
    const auto size = item.Size();
    if (size.Width < size.Height || size.Width > 16384 || size.Height < 480 || size.Height > 8192) return 0;
    auto pool = capture::Direct3D11CaptureFramePool::CreateFreeThreaded(gpu.projected,
        dx::DirectXPixelFormat::B8G8R8A8UIntNormalized, 2, size);
    auto session = pool.CreateCaptureSession(item);
    if (!valid()) return 0;
    session.StartCapture();
    int action = 0;
    while (valid()) {
        auto frame = pool.TryGetNextFrame();
        if (!frame) { Sleep(12); continue; }
        const auto actual = frame.ContentSize();
        if (actual.Width != size.Width || actual.Height != size.Height || !valid()) break;
        auto image = gpu.crop(frame, static_cast<UINT>(size.Width), static_cast<UINT>(size.Height));
        frame.Close();
        action = readPrompt(engine, image, true, valid);
        if (!action && valid()) action = readPrompt(engine, image, false, valid);
        if (action) break;
    }
    session.Close();
    pool.Close();
    if (action == turnOff && (!valid() || !checkBinding(runner))) return 0;
    return valid() ? action : 0;
}
#endif
} // namespace

#ifndef PLEX6_PROMPT_TEST
int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR args, int) {
    const DWORD pid = decimalPid(args ? args : L"");
    if (!pid) return 0;
    try {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
        return detect(pid);
    } catch (...) { return 0; }
}
#else
namespace {
void require(bool ok, const char* what) {
    if (!ok) { std::fprintf(stderr, "FAIL %s\n", what); std::exit(1); }
}
// Entirely synthetic. A memory DC holding a top-down DIB, never a screen DC.
Crop sample(const wchar_t* glyph, const wchar_t* action, int yOffset = 0, bool circled = false) {
    Crop crop{836, 331, 1440, {}};
    auto dc = CreateCompatibleDC(nullptr);
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = static_cast<LONG>(crop.width);
    info.bmiHeader.biHeight = -static_cast<LONG>(crop.height);
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    void* data = nullptr;
    HBITMAP dib = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &data, nullptr, 0);
    require(dib && data && dc, "in-memory image");
    auto prev = SelectObject(dc, dib);
    auto font = CreateFontW(-33,circled?12:0,0,0,FW_BOLD,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,DEFAULT_PITCH,L"Arial Narrow");
    auto oldFont = SelectObject(dc, font);
    std::fill_n(static_cast<uint32_t*>(data), crop.width * crop.height,
        circled ? 0xff92968au : 0xff716952u);
    SetBkMode(dc,TRANSPARENT);
    if (circled) {
        auto pen = CreatePen(PS_SOLID,2,RGB(255,255,255));
        auto oldPen = SelectObject(dc,pen);
        auto oldBrush = SelectObject(dc,GetStockObject(NULL_BRUSH));
        Ellipse(dc,130,118,166,154);
        SelectObject(dc,oldPen); SelectObject(dc,oldBrush); DeleteObject(pen);
        SetTextColor(dc,RGB(32,32,32));
        for (int dy=-1;dy<=1;dy++) for (int dx=-1;dx<=1;dx++) {
            TextOutW(dc,181+dx,120+dy,action,static_cast<int>(wcslen(action)));
            TextOutW(dc,530+dx,120+yOffset+dy,L"TV",2);
        }
    }
    SetTextColor(dc, RGB(253,253,253));
    TextOutW(dc, 140, 120, glyph, static_cast<int>(wcslen(glyph)));
    TextOutW(dc, 181, 120, action, static_cast<int>(wcslen(action)));
    TextOutW(dc, 530, 120+yOffset, L"TV", 2);
    GdiFlush();
    crop.bgra.assign(static_cast<uint32_t*>(data), static_cast<uint32_t*>(data)+crop.width*crop.height);
    SelectObject(dc,oldFont); SelectObject(dc,prev);
    DeleteObject(font); DeleteObject(dib); DeleteDC(dc);
    return crop;
}
}
int wmain() try {
    winrt::init_apartment(winrt::apartment_type::multi_threaded);
    require(decimalPid(L"123") == 123 && !decimalPid(L"0") && !decimalPid(L"4294967296") &&
        !decimalPid(L"123 123") && !decimalPid(L"+42") && !decimalPid(L"42 "), "strict decimal PID");
    require(permitsF(" # Enabled=0\r\nY = F # gamepad\n") &&
        permitsF("Enabled = 1; yes\n y=f // ok") && !permitsF("Y=F\nEnabled=0") &&
        !permitsF("Y=Z\n") && !permitsF("#Y=F") && !permitsF("Y=F\nY=G") &&
        !permitsF("Y=F1\n") && !permitsF("Y=F\nEnabled=0\nEnabled=1"), "bindings guards");
    std::vector<Word> row{{L"Y",15,98,20,28}, {L"TURN",51,100,66,24},
        {L"OFF",126,101,42,24},{L"TV",366,100,24,24}};
    require(classify(row,1440)==turnOff, "aligned off");
    row[0].text=L"F"; row[2].text=L"ON";
    require(classify(row,1440)==turnOn, "aligned on");
    row[3].y=134; require(!classify(row,1440), "different row");
    row[3].y=100; row[3].x=630; require(!classify(row,1440), "distant label");
    row[3].x=366; row[3].text=L"TVS"; require(!classify(row,1440), "partial target");
    row[3].text=L"TV"; row[2].text=L"0FF"; require(!classify(row,1440), "ambiguous text");
    row[2].text=L"OFF"; row[0].text=L"DON'T"; require(!classify(row,1440), "negated text");
    row[0].text=L"F";
    auto second=row;
    for (auto& w:second) w.y+=55;
    second[2].text=L"ON";
    row.insert(row.end(),second.begin(),second.end());
    require(!classify(row,1440), "conflicting rows");
    row.resize(3); require(!classify(row,1440), "missing TV");
    std::puts("PASS classifier, PID and binding guards");
    require(ProcessDiagnosticInfo::GetForCurrentProcess().Parent() != nullptr, "current process parent API");
    const auto engine=english();
    require(engine != nullptr, "en-US Windows OCR is unavailable");
    const auto valid=[] { return true; };
    const auto read=[&](const Crop& image) {
        const int binary=readPrompt(engine, image, true, valid);
        const int gray=readPrompt(engine, image, false, valid);
        std::printf("Synthetic OCR white mask %d, grayscale %d\n", binary, gray);
        return binary ? binary : gray;
    };
    require(read(sample(L"Y",L"TURN OFF")) == turnOff, "OCR Y TURN OFF TV");
    require(read(sample(L"F",L"TURN ON")) == turnOn, "OCR F TURN ON TV");
    require(read(sample(L"Y",L"TURN OFF",60)) == 0, "OCR split rows");
    require(read(sample(L"Y",L"TURN OFF",0,true)) == turnOff, "OCR circled Y outlined TURN OFF TV");
    require(read(sample(L"Y",L"TURN ON",0,true)) == turnOn, "OCR circled Y outlined TURN ON TV");
    require(read(sample(L"Y",L"TURN OFF",55,true)) == 0, "OCR circled Y split rows");
    std::puts("PASS synthetic offline Windows OCR");
    return 0;
} catch (const winrt::hresult_error& e) {
    std::fwprintf(stderr,L"WinRT test error %08X %ls\n",static_cast<unsigned>(e.code().value),e.message().c_str());
    return 2;
}
#endif
