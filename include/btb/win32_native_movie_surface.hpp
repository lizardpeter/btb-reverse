#pragma once
#if defined(_WIN32)
#include "btb/win32_original_directdraw.hpp"
#include "btb/win32_native_bink_surface.hpp"
#include <utility>
namespace btb::full_game {
// The enhanced movie banks no longer own DD7 surfaces. The faithful path
// retains its existing surface format, conversion, and clone operations.
// This wrapper is intentionally separate from the legacy RAD Bink ABI.
class Win32NativeMovieSurface {
    IDirectDrawSurface7* legacy_{};
    // Enhanced: a movie surface owned by the GPU scene.
    FrameScene* scene_{};
    FrameScene::Surface surface_{};
    int width_{},height_{};
public:
    Win32NativeMovieSurface()=default;
    ~Win32NativeMovieSurface(){reset();}
    Win32NativeMovieSurface(const Win32NativeMovieSurface&)=delete;
    Win32NativeMovieSurface& operator=(const Win32NativeMovieSurface&)=delete;
    Win32NativeMovieSurface(Win32NativeMovieSurface&& other) noexcept
        :legacy_(std::exchange(other.legacy_,nullptr)),scene_(std::exchange(other.scene_,nullptr)),
         surface_(std::exchange(other.surface_,0)),
         width_(std::exchange(other.width_,0)),height_(std::exchange(other.height_,0)){}
    Win32NativeMovieSurface& operator=(Win32NativeMovieSurface&& other) noexcept{
        if(this!=&other){reset();legacy_=std::exchange(other.legacy_,nullptr);
            scene_=std::exchange(other.scene_,nullptr);surface_=std::exchange(other.surface_,0);
            width_=std::exchange(other.width_,0);height_=std::exchange(other.height_,0);}
        return *this;
    }
    explicit operator bool() const noexcept{return legacy_||surface_;}
    void reset() noexcept{
        if(legacy_)legacy_->Release();
        if(scene_&&surface_)scene_->release_surface(surface_);
        legacy_=nullptr;scene_=nullptr;surface_=0;width_=height_=0;
    }
    bool allocate(Win32OriginalDirectDraw& renderer,int width,int height,std::string& error){
        reset();
        if(renderer.packed_mode()){
            surface_=renderer.scene()->create_surface(width,height,error);
            if(!surface_)return false;
            scene_=renderer.scene();
        }else if(!renderer.create_bink_offscreen_surface(width,height,legacy_,error))return false;
        width_=width;height_=height;error.clear();return true;
    }
    bool write(const bink32_recovered::BinkNativeYuVaFrame& frame,std::string& error){
        if(legacy_)return copy_native_bink_frame_to_directdraw(legacy_,frame,error);
        if(!surface_){error="native movie surface unavailable";return false;}
        return scene_->write_surface(surface_,frame,error);
    }
    bool blit(Win32OriginalDirectDraw& renderer,int x,int y,std::string& error) const{
        if(legacy_)return renderer.blit_bink_offscreen_surface(legacy_,width_,height_,x,y,error);
        if(!surface_){error="native movie surface unavailable";return false;}
        return scene_->draw_surface(surface_,x,y,error);
    }
    bool clone_from(Win32OriginalDirectDraw& renderer,const Win32NativeMovieSurface& source,std::string& error){
        if(this==&source||!source){error="invalid native movie snapshot source";return false;}
        reset();
        if(source.surface_){
            surface_=source.scene_->duplicate_surface(source.surface_,error);
            if(!surface_)return false;
            scene_=source.scene_;width_=source.width_;height_=source.height_;error.clear();return true;
        }
        if(!renderer.create_bink_offscreen_surface(source.width_,source.height_,legacy_,error))return false;
        RECT rect{0,0,source.width_,source.height_};
        const auto hr=legacy_->BltFast(0,0,source.legacy_,&rect,DDBLTFAST_WAIT);
        if(FAILED(hr)){reset();error="native movie duplicate overlay snapshot failed";return false;}
        width_=source.width_;height_=source.height_;error.clear();return true;
    }
};
}
#endif
