// Private wound material only. Its atlas is embedded in the ASI.
struct WoundRwImage {int flags,width,height,depth,stride;unsigned char* pixels;void* palette;};
static_assert(sizeof(WoundRwImage)==28);
bool detailedWoundTextures=true;
#ifdef CLASSIC_GTA3
constexpr std::uintptr_t woundImageCreate=0x5A9120,woundImageDestroy=0x5A9180,woundImagePixels=0x5A91E0;
constexpr std::uintptr_t woundImageFormat=0x5BBF80,woundRasterCreate=0x5AD930,woundRasterDestroy=0x5AD780,woundRasterImage=0x5BBF50;
constexpr std::uintptr_t woundTextureCreate=0x5A72D0,woundTextureDestroy=0x5A7330,woundMaterialTexture=0x5ADD10;
#else
constexpr std::uintptr_t woundImageCreate=0x651250,woundImageDestroy=0x6512B0,woundImagePixels=0x651310;
constexpr std::uintptr_t woundImageFormat=0x6602E0,woundRasterCreate=0x655490,woundRasterDestroy=0x6552E0,woundRasterImage=0x6602B0;
constexpr std::uintptr_t woundTextureCreate=0x64DE60,woundTextureDestroy=0x64DEC0,woundMaterialTexture=0x655890;
#endif
struct GoreWoundTextureCache {
    void* texture=nullptr;bool attempted=false;
    void release(){if(texture && goreRwLive())address<int __cdecl(void*)>(woundTextureDestroy)(texture);texture=nullptr;attempted=false;}
    ~GoreWoundTextureCache(){release();}
    void* raster() {
        auto* current=get();void* result=nullptr;
        if(current && goreRwLive() && accessible(current,4))std::memcpy(&result,current,4);
        return result; // Borrowed for this draw only; the shared cache owns it.
    }
    void* get() {
        if(!detailedWoundTextures || !goreRwLive())return nullptr;
        if(attempted)return texture;attempted=true;
        const auto fail=[](){log("Wound detail texture unavailable; using coloured geometry.\r\n");};
        for(const auto api:{woundImageCreate,woundImageDestroy,woundImagePixels,woundImageFormat,woundRasterCreate,woundRasterDestroy,woundRasterImage,woundTextureCreate,woundTextureDestroy,woundMaterialTexture})if(!imageCode(api,1)){fail();return nullptr;}
        constexpr int size=ragdoll::WoundAtlasSize;
        auto* image=address<WoundRwImage* __cdecl(int,int,int)>(woundImageCreate)(size,size,32);
        if(!image){fail();return nullptr;}
        const auto destroyImage=address<int __cdecl(WoundRwImage*)>(woundImageDestroy);
        if(address<WoundRwImage* __cdecl(WoundRwImage*)>(woundImagePixels)(image)!=image ||
            !accessible(image,sizeof(*image)) || image->width!=size || image->height!=size || image->depth!=32 ||
            image->stride<size*4 || image->stride>size*4+4096 || !accessible(image->pixels,image->stride*size,true)) {
            destroyImage(image);fail();return nullptr;
        }
        for(unsigned y=0;y<size;++y)for(unsigned x=0;x<size;++x){const auto color=ragdoll::woundAtlasPixel(x,y);std::memcpy(image->pixels+y*image->stride+x*4,color.data(),4);}
        int width=0,height=0,depth=0,format=0;
        if(!address<WoundRwImage* __cdecl(WoundRwImage*,int,int*,int*,int*,int*)>(woundImageFormat)(image,4,&width,&height,&depth,&format) ||
            width!=size || height!=size || (depth!=16 && depth!=24 && depth!=32)) {destroyImage(image);fail();return nullptr;}
        auto* raster=address<void* __cdecl(int,int,int,int)>(woundRasterCreate)(width,height,depth,format);
        if(!raster){destroyImage(image);fail();return nullptr;}
        const bool uploaded=address<void* __cdecl(void*,WoundRwImage*)>(woundRasterImage)(raster,image)!=nullptr;
        destroyImage(image);
        if(!uploaded){address<int __cdecl(void*)>(woundRasterDestroy)(raster);fail();return nullptr;}
        texture=address<void* __cdecl(void*)>(woundTextureCreate)(raster);
        if(!texture){address<int __cdecl(void*)>(woundRasterDestroy)(raster);fail();return nullptr;}
        // RwTexture filtering/addressing word: linear filtering, clamp U/V.
        if(accessible(texture,0x58,true)) {
            auto* field=static_cast<std::byte*>(texture)+0x50;unsigned flags=0;std::memcpy(&flags,field,4);flags=(flags&0xFFFF0000u)|0x3302u;std::memcpy(field,&flags,4);
        }
        log("Embedded wound material ready: 512px tissue/bone atlas.\r\n");return texture;
    }
} goreWoundTexture;
