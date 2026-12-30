#include "window_placement.h"
#include "ui/host_logging.h"
#include <SDL.h>
#include <SDL_syswm.h>
#include <windows.h>
#include <io.h>
#include <algorithm>

namespace BroTracker {
namespace {
WindowWorkArea WorkArea(HMONITOR monitor) {
    MONITORINFOEXW info{};info.cbSize=sizeof(info);
    if(!GetMonitorInfoW(monitor,reinterpret_cast<MONITORINFO*>(&info)))return {};
    DISPLAY_DEVICEW device{};device.cb=sizeof(device);
    // A display index/name can be reassigned after unplugging a monitor. Without
    // a monitor interface identity, prefer default placement over a false match.
    if(!EnumDisplayDevicesW(info.szDevice,0,&device,EDD_GET_DEVICE_INTERFACE_NAME) || !*device.DeviceID)return {};
    std::wstring id=std::wstring(L"interface:")+device.DeviceID;
    std::transform(id.begin(),id.end(),id.begin(),[](wchar_t c){return c>=L'A' && c<=L'Z'?c+L'a'-L'A':c;});
    const auto size=WideCharToMultiByte(CP_UTF8,0,id.data(),int(id.size()),nullptr,0,nullptr,nullptr);
    std::string utf8(size,0);WideCharToMultiByte(CP_UTF8,0,id.data(),int(id.size()),utf8.data(),size,nullptr,nullptr);
    return {utf8,info.rcWork.left,info.rcWork.top,info.rcWork.right-info.rcWork.left,info.rcWork.bottom-info.rcWork.top};
}
BOOL CALLBACK Collect(HMONITOR monitor,HDC,LPRECT,LPARAM context) {
    auto& displays=*reinterpret_cast<std::vector<WindowWorkArea>*>(context);
    auto area=WorkArea(monitor);if(!area.identity.empty())displays.push_back(std::move(area));return TRUE;
}
HWND Native(SDL_Window* window) {
    SDL_SysWMinfo info{};SDL_VERSION(&info.version);
    return window && SDL_GetWindowWMInfo(window,&info)?info.info.win.window:nullptr;
}
}
bool ReadWindowPlacement(const std::filesystem::path& path,WindowPlacementRecord& out) {
    FILE* file=_wfopen(path.c_str(),L"rb");if(!file)return false;
    char bytes[1025];const auto n=std::fread(bytes,1,sizeof(bytes),file);
    bool ok=!std::ferror(file) && n<=1024;ok=std::fclose(file)==0 && ok;
    return ok && DecodeWindowPlacement(std::string(bytes,n),out);
}
bool WriteWindowPlacement(const std::filesystem::path& path,const WindowPlacementRecord& r) {
    const auto text=EncodeWindowPlacement(r);if(text.empty())return false;
    auto temp=path;temp+=L"."+std::to_wstring(GetCurrentProcessId())+L".tmp";
    FILE* file=_wfopen(temp.c_str(),L"wbx");if(!file)return false;
    bool ok=std::fwrite(text.data(),1,text.size(),file)==text.size();
    ok=std::fflush(file)==0 && ok;ok=_commit(_fileno(file))==0 && ok;ok=std::fclose(file)==0 && ok;
    if(ok)ok=MoveFileExW(temp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)!=0;
    if(!ok)DeleteFileW(temp.c_str()); // Only the exclusively created file above is ours.
    return ok;
}
void WindowsWindowPlacement::BeforeShow(SDL_Window* window) {
    if(!enabled_)return;
    WindowPlacementRecord saved;std::vector<WindowWorkArea> displays;
    RECT rect{};int x=0,y=0;const auto hwnd=Native(window);
    bool restored=ReadWindowPlacement(path_,saved) && hwnd && GetWindowRect(hwnd,&rect) &&
        EnumDisplayMonitors(nullptr,nullptr,Collect,reinterpret_cast<LPARAM>(&displays)) &&
        ResolveWindowPlacement(saved,displays,rect.right-rect.left,rect.bottom-rect.top,x,y);
    if(restored) {
        const auto original=rect;RECT placed{};int checked_x=0,checked_y=0;
        restored=SetWindowPos(hwnd,nullptr,x,y,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE)!=0 &&
            GetWindowRect(hwnd,&placed) &&
            ResolveWindowPlacement(saved,displays,placed.right-placed.left,placed.bottom-placed.top,checked_x,checked_y) &&
            placed.left==checked_x && placed.top==checked_y;
        // Moving between DPI contexts may change non-client frame dimensions.
        // Recheck the actual hidden window, falling back without a visible jump.
        if(!restored)SetWindowPos(hwnd,nullptr,original.left,original.top,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);
    }
    HostLog(log_,HostLogLevel::Basic,"Window placement",restored?"Restored saved monitor/normal position before show":"Default placement; missing, invalid or inaccessible saved placement");
}
void WindowsWindowPlacement::Observe(SDL_Window* window) {
    if(!enabled_ || !window)return;
    const auto hwnd=Native(window);const auto flags=SDL_GetWindowFlags(window);RECT rect{};
    const bool normal=hwnd && !IsIconic(hwnd) && !IsZoomed(hwnd) &&
        !(flags&(SDL_WINDOW_MINIMIZED|SDL_WINDOW_MAXIMIZED|SDL_WINDOW_FULLSCREEN_DESKTOP));
    if(!normal || !GetWindowRect(hwnd,&rect))return;
    const auto display=WorkArea(MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST));
    if(RememberWindowPlacement(normal_,true,display,rect.left,rect.top,rect.right-rect.left,rect.bottom-rect.top))
        have_normal_=true;
}
void WindowsWindowPlacement::Save() {
    if(enabled_ && have_normal_)HostLog(log_,HostLogLevel::Basic,"Window placement",
        WriteWindowPlacement(path_,normal_)?"Normal position saved on close":"Could not save normal position; previous preference retained");
}
}
