// Offline C++17 material baker. Run from Source with the output path as argv[1].
// A soft union of fluids, displaced by several scales of surface irregularity.
// The packed stream stores opacity plus an index into a wet, dark red palette.
// This work is never performed on a game's render thread.
#include "BloodArt.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <vector>
using namespace ragdoll;
namespace {
using Pixel=std::array<unsigned char,2>; // opacity, shade
using Image=std::vector<Pixel>;
constexpr int N=256, SS=3, W=N*SS;
constexpr float tau=6.2831853f;
float sat(float a) {return std::clamp(a,0.f,1.f);}
float lerp(float a,float b,float t) {return a+(b-a)*t;}
float ease(float t) {t=sat(t);return t*t*(3-2*t);}
unsigned hash32(unsigned x) {
    x^=x>>16;x*=0x7feb352dU;x^=x>>15;x*=0x846ca68bU;return x^(x>>16);
}
float noise(float x,float y,unsigned key) {
    int i=int(std::floor(x)),j=int(std::floor(y));
    float a=ease(x-i),b=ease(y-j);
    auto h=[&](unsigned u,unsigned v){return (hash32(u*92837111u+v*689287499u+key)&65535)/32767.5f-1;};
    return lerp(lerp(h(i,j),h(i+1,j),a),lerp(h(i,j+1),h(i+1,j+1),a),b);
}
struct Film {
    std::vector<float> field=std::vector<float>(W*W,-64.f);
    unsigned rng;
    explicit Film(unsigned id):rng(1771+12991*id){}
    float random(float l=0,float h=1) {return lerp(l,h,(hash32(++rng)&65535)/65535.f);}
    float bell(){return random()+random()+random()-1.5f;}
    void oval(float x,float y,float a,float b,float angle=0,float seam=.6f) {
        const float c=std::cos(angle),s=std::sin(angle);
        const int dx=int((std::abs(a*c)+std::abs(b*s)+seam+3)*SS);
        const int dy=int((std::abs(a*s)+std::abs(b*c)+seam+3)*SS);
        for(int j=std::max(0,int(y*SS)-dy);j<std::min(W,int(y*SS)+dy);++j)
            for(int i=std::max(0,int(x*SS)-dx);i<std::min(W,int(x*SS)+dx);++i) {
                const float u=(i+.5f)/SS-x,v=(j+.5f)/SS-y;
                const float p=(u*c+v*s)/a,q=(v*c-u*s)/b;
                float d=(1-std::sqrt(p*p+q*q))*std::min(a,b);
                float& prev=field[j*W+i];
                float h=sat(1-std::abs(prev-d)/seam);
                prev=std::max(prev,d)+.25f*h*h*seam;
            }
    }
    // Branching, tapered rivulets with thicker beads at the tips.
    void run(float x,float y,float angle,float length,float width,float end,float curve) {
        float lastX=x,lastY=y,phase=random(0,tau);
        for(float t=0;t<=length;t+=.65f) {
            const float f=t/length,off=curve*f*f+.45f*std::sin(t*.17f+phase)+.7f*std::sin(t*.066f+phase);
            const float r=lerp(width,end,std::sqrt(f))*(1+.16f*std::sin(t*.32f+phase));
            lastX=x+t*std::cos(angle)-off*std::sin(angle);
            lastY=y+t*std::sin(angle)+off*std::cos(angle);
            oval(lastX,lastY,r,r,0,.18f);
        }
        oval(lastX,lastY,end*1.6f,end*1.32f,angle);
    }
    void pool(int style) {
        // Fatter feed area at the origin. The longest tongue runs along +u.
        switch(style) {
        case 0: oval(117,130,76,67,-.24f);oval(168,141,45,46,.1f,22);oval(90,172,43,34,.4f,23);break;
        case 1: oval(97,124,62,55);oval(163,150,59,49,-.3f,19);oval(135,102,42,44,0,17);oval(206,111,25,18,.52f,13);break;
        case 2: oval(94,132,65,63,.38f);oval(146,133,61,36,-.14f,20);oval(186,111,41,22,-.56f,12);oval(215,87,19,16,0,8);break;
        case 3: oval(99,144,63,62,-.28f);oval(159,102,75,32,-.48f,26);oval(185,163,40,20,.12f,13);break;
        case 4: oval(86,123,50,58,.28f);oval(148,116,67,24,.24f,18);oval(197,139,35,43,-.3f,10);oval(151,160,29,23,.3f,11);break;
        default: oval(111,126,81,48,.57f);oval(158,139,65,60,-.2f,20);oval(118,167,35,33,.3f,11);break;
        }
        for(int i=0;i<39;++i) {
            float a=random(0,tau),x=128,y=128;
            for(int t=0;t<108;++t) {
                float px=x+std::cos(a),py=y+std::sin(a);
                if(field[int(py*SS)*W+int(px*SS)]<-.01f)break;
                x=px;y=py;
            }
            const float r=random(2,11);
            if(i<13)run(x-std::cos(a)*5,y-std::sin(a)*5,a,random(10,29),random(3,9),random(.65f,3.5f),random(-7,7));
            else oval(x,y,r,r*random(.45f,1.1f),a,5.f);
        }
        for(int i=0;i<118;++i) {
            const float a=random(0,tau),r=random(65,117),b=random();
            oval(123+r*std::cos(a),129+r*std::sin(a)*.84f,.5f+3.2f*b*b*b,.34f+2.5f*b*b*b,a);
        }
    }
    void impact(BloodDecal kind) {
        bool wide=kind==BloodDecal::SpatterWide,heavy=kind==BloodDecal::Splash;
        bool wall=kind==BloodDecal::WallRun,mist=kind==BloodDecal::Mist;
        const float x=wall?128:100,y=wall?176:128;
        float size=heavy?31:wall?21:wide?15:13;
        if(!mist) {
            oval(x,y,size*1.25f,size*.83f,.12f);
            for(int i=0;i<32;++i) {
                float a=random(0,tau),t=random(.4f,1.23f),b=random(.1f,.42f)*size;
                oval(x+size*t*1.27f*std::cos(a),y+size*t*.78f*std::sin(a),b*1.15f,b,a,2);
            }
            for(int i=0;i<(heavy?24:13);++i) {
                float a=bell()*(wide?1.52f:.8f)+(i%5==1?tau*.5f:0);
                float l=random(size*1.3f,heavy?90.f:62.f);
                if(std::cos(a)<0)l*=.65f;
                run(x,y,a,l,random(1.25f,size*.18f),random(.25f,1.3f),random(-4,4));
            }
        }
        if(wall) {
            run(116,174,-tau/4,112,2.72f,1.04f,-1);
            run(133,177,-tau/4,73,1.85f,.72f,1.4f);
            run(148,176,-tau/4,153,2.82f,1.28f,1.1f);
            run(102,171,-tau/4,44,1.9f,.72f,.5f);
            run(162,181,-tau/4,30,1.7f,.62f,.2f);
        }
        if(wall) {
            for(int i=0;i<10;++i) {
                float sx=random(52,202),sy=random(134,206);
                if(std::abs(sx-128)<38)continue;
                oval(sx,sy,random(1,3),random(1,3));
                run(sx,sy,-tau/4,random(5,28),1,.46f,random(-1,1));
            }
        }
        // A cone of fine airborne drops, with elongated, separated larger ones.
        for(int i=0;i<(mist?780:heavy?540:375);++i) {
            float a=bell()*(wide?1.88f:mist?1.43f:.96f);
            if(i%5==0)a=random(0,tau);
            const float d=random(),r=8+136*d*d;
            float px=x+std::cos(a)*r,py=y+std::sin(a)*r*(wall?.59f:1.f);
            if(px<25 || px>247 || py<8 || py>248 || (wall && py>233))continue;
            const float z=random(),b=(.46f+2.45f*z*z*z*z)*(mist?.55f:heavy?1.23f:1);
            oval(px,py,b*(1+r*.006f*random(.1f,2.f)),b,a);
        }
    }
    void trail(bool smear) {
        if(smear) {
            oval(78,131,44,27,-.07f);
            for(int i=0;i<105;++i) {
                float y=130+bell()*32,l=random(20,82);
                oval(56+l,y,l,random(.35f,2.9f),.045f+random(-.04f,.04f));
            }
        } else {
            oval(94,135,13,11,-.1f);oval(165,109,8,6,.12f);oval(197,127,5,4,.01f);
        }
        for(int i=0;i<95;++i){float a=random();oval(random(31,233),127+bell()*44,.6f+3*a*a,.42f+1.9f*a*a);}
    }
    float sample(float x,float y) const {
        int i=std::clamp(int(x*SS),0,W-1),j=std::clamp(int(y*SS),0,W-1);
        return field[j*W+i];
    }
    Image finish(bool pool,bool small=false) const {
        Image out(N*N);
        for(int y=2;y<N-2;++y)for(int x=2;x<N-2;++x) {
            float t=noise(x*.043f,y*.043f,rng),u=noise(x*.13f,y*.13f,rng+1),g=noise(x*.61f,y*.61f,rng+2);
            float dx=pool?5*t+2.7f*u+1.1f*g:.39f*u+.25f*g;
            float dy=pool?5*noise(x*.047f,y*.047f,rng+3)+2.6f*noise(x*.127f,y*.127f,rng+4)+g:.44f*t+.23f*g;
            float px=x+.5f+dx,py=y+.5f+dy,d=sample(px,py);
            if(d<-2.5f)continue;
            float cover=0;
            for(int j=-1;j<=1;++j)for(int i=-1;i<=1;++i)
                cover+=sat(.57f+sample(px+i/3.f,py+j/3.f)*1.7f);
            cover/=9;
            if(pool && d<0)cover=std::max(cover,.27f*ease(1+d*.55f)*(.78f+.2f*g));
            if(cover<.018f)continue;
            const float thin=1-ease(d/(pool?21.f:8.f));
            const float rim=1-ease(std::abs(d-.92f)/1.4f);
            const float face=sat((sample(px-.64f,py+.68f)-sample(px+.64f,py-.68f))*.62f);
            const float bounce=noise(px*.025f,py*.025f,rng+9);
            const float soft=ease((bounce+.23f*t+.2f*u-.24f)*1.9f);
            float shade=39+44*thin+10*t+6*u+6*g+11*bounce+soft*26;
            shade+=rim*(17+143*face*face*(.76f+.24f*g));
            if(!pool)shade+=4*u-16*rim-6;
            // Grazing highlights collect on shallow wrinkles in the film.
            // Break the reflection into short, interrupted bands.
            if(pool) {
                float ridge=1-ease(std::abs(noise(px*.031f,py*.108f,rng+27)+.18f*u+.12f*g)*7);
                shade+=ridge*ease((bounce+.24f*t+.14f*g-.22f)*2.3f)*86;
            }
            float alpha=cover*(pool?253-20*thin+5*g:small?230+12*g:246-15*thin+10*g);
            alpha*=ease((std::min({x,y,N-1-x,N-1-y})-2)/6.f);
            if(alpha>=2)out[y*N+x]={static_cast<unsigned char>(std::min(255.f,alpha)),static_cast<unsigned char>(std::clamp(shade,0.f,255.f))};
        }
        return out;
    }
};
void emit(std::ofstream& f,const char* name,const std::vector<unsigned>& values,const char* type="unsigned char") {
    f<<"static constexpr "<<type<<" "<<name<<"[]={\n";
    int i=0;
    for(auto v:values)f<<v<<((++i%32)?",":",\n");
    f<<"\n};\n";
}
void pack(const Image& im,std::vector<unsigned>& data) {
    for(unsigned i=0;i<im.size();) {
        if(im[i][0]){data.push_back(im[i][0]);data.push_back(im[i][1]);++i;}
        else {
            unsigned begin=i;
            while(i<im.size() && i-begin<256 && !im[i][0])++i;
            data.push_back(0);data.push_back(i-begin-1);
        }
    }
}
}
int main(int argc,char** argv) {
    if(argc!=2)return 1;
    std::ofstream f(argv[1]);
    f<<"// Generated by tools/bake_liquid.cpp. Regenerate with the same enum order.\n";
    std::vector<unsigned> data,offsets{0},palette,native;
    for(int i=0;i<256;++i) {
        float a=std::min(1.f,i/119.f),b=sat((i-119)/136.f);
        palette.push_back(unsigned(19+120*a+94*b));
        palette.push_back(unsigned(1+7*a*a+163*b));
        palette.push_back(unsigned(4+10*a+153*b));
    }
    std::vector<Image> frames;
    for(unsigned i=0;i<BloodDecalCount;++i) {
        Film film(i);
        auto d=static_cast<BloodDecal>(i);
        if(bloodDecalIsPool(d))film.pool(i<3?i:i-7);
        else if(d==BloodDecal::Drops || d==BloodDecal::Smear)film.trail(d==BloodDecal::Smear);
        else film.impact(d);
        frames.push_back(film.finish(bloodDecalIsPool(d),d==BloodDecal::Mist));
        pack(frames.back(),data);offsets.push_back(data.size());
    }
    Film bead(97),jet(46);
    bead.oval(128,128,70,92,.07f);
    jet.oval(117,131,77,50,.2f);jet.oval(167,94,45,29,-.45f,12);
    jet.oval(213,151,11,9);
    for(const Image& im:{frames[2],frames[9],jet.finish(false),bead.finish(false)}) {
        for(int y=0;y<N;y+=4)for(int x=0;x<N;x+=4) {
            unsigned a=0,c=0;
            for(int j=0;j<4;++j)for(int i=0;i<4;++i) {
                auto p=im[(y+j)*N+x+i];a+=p[0];c+=p[0]*p[1];
            }
            unsigned q=a?c/a:54;
            for(int k=0;k<3;++k)native.push_back(palette[3*q+k]);
            native.push_back(a/16);
        }
    }
    emit(f,"liquidPalette",palette);
    emit(f,"liquidOffsets",offsets,"unsigned");
    emit(f,"liquidStream",data);
    emit(f,"liquidNative",native);
    f.close();return f?0:1;
}
