#include "ui/icon_atlas.hpp"

#include <algorithm>
#include <array>
#include <filesystem>
#include <vector>

#include <objidl.h>
#include <gdiplus.h>

namespace xpplayer::ui {
namespace fs = std::filesystem;
namespace {
constexpr COLORREF kFace = RGB(192, 192, 192);
constexpr COLORREF kDark = RGB(0, 0, 0);
constexpr COLORREF kActiveInk = RGB(0, 0, 0);
constexpr COLORREF kDisabledInk = RGB(128, 128, 128);
constexpr COLORREF kWhite = RGB(255, 255, 255);

std::wstring appDataDirectory() {
    wchar_t buffer[MAX_PATH] = {};
    const DWORD length = GetEnvironmentVariableW(L"APPDATA", buffer, MAX_PATH);
    if (length > 0 && length < MAX_PATH)
        return (fs::path(buffer) / L"XP Mini Player").wstring();
    return {};
}
std::wstring executableDirectory() {
    wchar_t buffer[32768] = {};
    const DWORD length = GetModuleFileNameW(nullptr, buffer, static_cast<DWORD>(std::size(buffer)));
    if (length == 0 || length >= std::size(buffer)) return {};
    return fs::path(buffer).parent_path().wstring();
}
void pixel(HDC dc, int x, int y, int width, int height, COLORREF color) {
    if (!dc || width <= 0 || height <= 0) return;
    const RECT rect{x, y, x + width, y + height};
    if (SetDCBrushColor(dc, color) == CLR_INVALID ||
        !FillRect(dc, &rect, static_cast<HBRUSH>(GetStockObject(DC_BRUSH))))
        OutputDebugStringW(L"XP Mini Player: built-in icon drawing failed.\n");
}
void drawCaptionGlyph(HDC dc, IconAtlas::Caption which, RECT area, bool pressed) {
    if (!dc) return;
    if (pressed) OffsetRect(&area, 1, 1);
    const int width = static_cast<int>(area.right - area.left);
    const int height = static_cast<int>(area.bottom - area.top);
    const int x = area.left + (width - 8) / 2;
    const int y = area.top + (height - 8) / 2;
    auto bar = [&](int px, int py, int w, int h) { pixel(dc, x + px, y + py, w, h, kDark); };
    if (which == IconAtlas::Caption::Minimize) bar(0, 6, 8, 2);
    else for (int i = 0; i < 4; ++i) {
        bar(i, i, 2, 2);
        bar(6 - i, i, 2, 2);
    }
}
void drawToolGlyph(HDC dc, IconAtlas::Tool which, RECT area, bool pressed, bool enabled) {
    if (!dc) return;
    if (pressed) OffsetRect(&area, 1, 1);
    const int width = static_cast<int>(area.right - area.left);
    const int height = static_cast<int>(area.bottom - area.top);
    const int x0 = area.left + (width - 16) / 2;
    const int y0 = area.top + (height - 16) / 2;
    const COLORREF ink = enabled ? kActiveInk : kDisabledInk;
    auto P = [&](int x, int y, int w, int h) { pixel(dc, x0 + x, y0 + y, w, h, ink); };
    auto F = [&](int x, int y, int w, int h, COLORREF c) { pixel(dc, x0 + x, y0 + y, w, h, c); };
    auto rightTriangle = [&](int x) { for (int i=0;i<6;++i) P(x+i,2+i,1,12-2*i); };
    auto leftTriangle = [&](int x) { for (int i=0;i<6;++i) P(x+5-i,2+i,1,12-2*i); };
    switch (which) {
        case IconAtlas::Tool::Previous:
            P(-1,2,2,12); leftTriangle(1); leftTriangle(9); break;
        case IconAtlas::Tool::Play: rightTriangle(5); break;
        case IconAtlas::Tool::Pause: P(3,2,3,12); P(10,2,3,12); break;
        case IconAtlas::Tool::Next: rightTriangle(1); rightTriangle(9); P(15,2,2,12); break;
        case IconAtlas::Tool::Playlist:
            for(int i=0;i<3;++i){P(1,2+i*5,3,3);P(6,3+i*5,9,1);P(6,4+i*5,7,1);} break;
        case IconAtlas::Tool::AddTrack: P(6,2,4,12); P(2,6,12,4); break;
        case IconAtlas::Tool::Artwork: {
            const COLORREF outline=enabled?kDark:kDisabledInk;
            const COLORREF sky=enabled?RGB(128,176,224):kFace;
            F(1,2,14,12,outline); F(2,3,12,10,enabled?kWhite:kFace);
            F(2,3,12,5,sky); F(3,5,2,2,enabled?RGB(255,204,0):kDisabledInk);
            const COLORREF mountain=enabled?RGB(48,96,48):kDisabledInk;
            for(int i=0;i<5;++i)F(5+i,9-i,2*(5-i)+1,i+1,mountain);
            for(int i=0;i<4;++i)F(9+i,12-i,2*(4-i)+1,i+1,mountain);
            break;
        }
        case IconAtlas::Tool::Info:
            for(int y=0;y<16;++y)for(int x=0;x<16;++x){
                const int dx=x-8,dy=y-8,d2=dx*dx+dy*dy;
                if(d2<=49&&d2>25)F(x,y,1,1,ink);
            }
            P(7,4,2,2);P(7,7,2,1);P(6,8,4,1);P(7,9,2,4);P(6,12,4,1);break;
        case IconAtlas::Tool::Repeat:
            for(int y=0;y<16;++y)for(int x=0;x<16;++x){
                const int dx=x-8,dy=y-8,d2=dx*dx+dy*dy;
                if(d2<=49&&d2>25)P(x,y,1,1);
            }
            F(10,0,4,5,kFace);P(10,1,3,1);P(11,2,2,1);P(12,3,1,1);
            F(2,11,4,5,kFace);P(3,14,3,1);P(3,13,2,1);P(3,12,1,1);break;
        case IconAtlas::Tool::Speaker:
            P(1,6,3,4);P(4,4,2,8);P(6,3,1,10);P(7,2,1,12);
            P(10,5,1,1);P(11,6,1,1);P(11,9,1,1);P(10,10,1,1);
            P(12,4,1,1);P(13,5,1,2);P(13,9,1,2);P(12,11,1,1);break;
        case IconAtlas::Tool::Muted: {
            P(1,6,3,4);P(4,4,2,8);P(6,3,1,10);P(7,2,1,12);
            const COLORREF red=RGB(192,0,0);
            for(int i=0;i<4;++i){F(10+i,6+i,2,2,red);F(12-i,6+i,2,2,red);}
            break;
        }
    }
}
} // namespace

IconAtlas::~IconAtlas() {
    for(auto& [name,entry]:entries_){(void)name;if(entry.bitmap)DeleteObject(entry.bitmap);}
}
std::wstring IconAtlas::defaultIconDirectory(){return L"assets\\icons";}

HBITMAP IconAtlas::loadImage(const std::wstring& path,int& width,int& height) {
    if(GetFileAttributesW(path.c_str())==INVALID_FILE_ATTRIBUTES)return nullptr;
    Gdiplus::Bitmap source(path.c_str());
    if(source.GetLastStatus()!=Gdiplus::Ok||source.GetWidth()==0||source.GetHeight()==0)return nullptr;
    BITMAPINFO info{};
    info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth=16;info.bmiHeader.biHeight=-16;
    info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;info.bmiHeader.biCompression=BI_RGB;
    void* bits=nullptr;
    const HDC screen=GetDC(nullptr);
    HBITMAP dib=CreateDIBSection(screen,&info,DIB_RGB_COLORS,&bits,nullptr,0);
    if(screen)ReleaseDC(nullptr,screen);
    if(!dib||!bits){if(dib)DeleteObject(dib);return nullptr;}
    const HDC memory=CreateCompatibleDC(nullptr);
    if(!memory){DeleteObject(dib);return nullptr;}
    const HGDIOBJ previous=SelectObject(memory,dib);
    if(!previous||previous==HGDI_ERROR){DeleteDC(memory);DeleteObject(dib);return nullptr;}
    Gdiplus::Graphics graphics(memory);
    if(graphics.GetLastStatus()==Gdiplus::Ok){
        graphics.SetCompositingMode(Gdiplus::CompositingModeSourceCopy);
        graphics.SetInterpolationMode(Gdiplus::InterpolationModeNearestNeighbor);
        graphics.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
        graphics.Clear(Gdiplus::Color(0,0,0,0));
        graphics.DrawImage(&source,Gdiplus::Rect(0,0,16,16));
        graphics.Flush();
    }
    SelectObject(memory,previous);DeleteDC(memory);
    width=16;height=16;return dib;
}
void IconAtlas::reload(){
    for(auto& [name,entry]:entries_){(void)name;if(entry.bitmap)DeleteObject(entry.bitmap);}
    entries_.clear();
}
const wchar_t* IconAtlas::toolName(Tool which){
    switch(which){
        case Tool::Previous:return L"transport_previous";
        case Tool::Play:return L"transport_play";
        case Tool::Pause:return L"transport_pause";
        case Tool::Next:return L"transport_next";
        case Tool::Playlist:return L"toolbar_playlist";
        case Tool::AddTrack:return L"toolbar_add_track";
        case Tool::Artwork:return L"toolbar_artwork";
        case Tool::Info:return L"toolbar_info";
        case Tool::Repeat:return L"toolbar_repeat";
        case Tool::Speaker:return L"toolbar_speaker";
        case Tool::Muted:return L"toolbar_speaker_muted";
    }
    return L"";
}
const IconAtlas::Entry* IconAtlas::find(const std::wstring& name){
    const auto cached=entries_.find(name);
    if(cached!=entries_.end())return cached->second.bitmap?&cached->second:nullptr;
    Entry entry;
    std::vector<fs::path> directories;
    const auto appData=appDataDirectory();
    if(!appData.empty())directories.push_back(fs::path(appData)/L"icons");
    const auto exeDir=executableDirectory();
    if(!exeDir.empty())directories.push_back(fs::path(exeDir)/L"assets"/L"icons");
    directories.push_back(fs::path(L"assets")/L"icons");
    constexpr std::array<const wchar_t*,2> extensions{L".png",L".bmp"};
    for(const auto& directory:directories){
        for(const auto* extension:extensions){
            int imageWidth=0,imageHeight=0;
            const auto path=directory/(name+extension);
            if(HBITMAP bitmap=loadImage(path.wstring(),imageWidth,imageHeight)){
                entry.bitmap=bitmap;entry.width=imageWidth;entry.height=imageHeight;break;
            }
        }
        if(entry.bitmap)break;
    }
    const auto [inserted,wasInserted]=entries_.emplace(name,entry);
    (void)wasInserted;
    return inserted->second.bitmap?&inserted->second:nullptr;
}
bool IconAtlas::drawTexture(HDC dc,const wchar_t* name,RECT dst,bool pressed,bool enabled){
    if(!dc||!name||*name==L'\0')return false;
    const Entry* entry=find(name);
    if(!entry||!entry->bitmap)return false;
    if(pressed)OffsetRect(&dst,1,1);
    const int width=static_cast<int>(dst.right-dst.left);
    const int height=static_cast<int>(dst.bottom-dst.top);
    const int size=std::max(1,std::min(width,height));
    const int x=dst.left+(width-size)/2,y=dst.top+(height-size)/2;
    const HDC memory=CreateCompatibleDC(dc);
    if(!memory)return false;
    const HGDIOBJ previous=SelectObject(memory,entry->bitmap);
    if(!previous||previous==HGDI_ERROR){DeleteDC(memory);return false;}
    const BLENDFUNCTION blend{AC_SRC_OVER,0,enabled?static_cast<BYTE>(255):static_cast<BYTE>(110),AC_SRC_ALPHA};
    const BOOL result=AlphaBlend(dc,x,y,size,size,memory,0,0,entry->width,entry->height,blend);
    SelectObject(memory,previous);DeleteDC(memory);
    return result!=FALSE;
}
bool IconAtlas::draw(HDC dc,Caption which,RECT dst,bool pressed){
    if(!dc)return false;
    const auto* name=which==Caption::Minimize?L"caption_minimize":L"caption_close";
    if(!drawTexture(dc,name,dst,pressed,true))drawCaptionGlyph(dc,which,dst,pressed);
    return true;
}
bool IconAtlas::draw(HDC dc,Tool which,RECT dst,bool pressed,bool enabled){
    if(!dc)return false;
    if(!drawTexture(dc,toolName(which),dst,pressed,enabled))drawToolGlyph(dc,which,dst,pressed,enabled);
    return true;
}
} // namespace xpplayer::ui
