#pragma once
#if defined(_WIN32)
#include "btb/win32_game_renderer.hpp"
#include <memory>
#include <string>
#include <utility>
namespace btb::full_game {
// A native-decoded movie's frame, held by whichever renderer runs: a DD7
// offscreen surface in the faithful build, a GPU scene surface in the
// enhanced build. Separate from the legacy RAD Bink ABI.
class Win32NativeMovieSurface {
    std::unique_ptr<Win32GameRenderer::MovieSurface> surface_{};
public:
    explicit operator bool() const noexcept{return surface_!=nullptr;}
    void reset() noexcept{surface_.reset();}
    bool allocate(Win32GameRenderer& renderer,int width,int height,std::string& error){
        surface_=renderer.create_movie_surface(width,height,error);
        return surface_!=nullptr;
    }
    bool write(const bink32_recovered::BinkNativeYuVaFrame& frame,std::string& error){
        if(!surface_){error="native movie surface unavailable";return false;}
        return surface_->write(frame,error);
    }
    bool blit(Win32GameRenderer&,int x,int y,std::string& error) const{
        if(!surface_){error="native movie surface unavailable";return false;}
        return surface_->blit(x,y,error);
    }
    bool clone_from(Win32GameRenderer&,const Win32NativeMovieSurface& source,std::string& error){
        if(this==&source||!source){error="invalid native movie snapshot source";return false;}
        auto copy=source.surface_->duplicate(error);
        if(!copy)return false;
        surface_=std::move(copy);error.clear();return true;
    }
};
}
#endif
