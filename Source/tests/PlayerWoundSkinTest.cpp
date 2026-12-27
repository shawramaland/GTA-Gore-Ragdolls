#include "BallisticWounds.h"
#include "LiquidBlood.h"
#include <iostream>
#include <limits>

using namespace ragdoll;
int main() {
    bool ok=true;
    auto check=[&](bool pass,const char* label) {
        if(!pass){std::cerr<<"FAIL "<<label<<'\n';ok=false;}
    };
    // The simulation has one torso. The shirt has a separate moving node.
    Pose pose;for(auto& bone:pose)bone.setIdentity();
    std::vector<SurfaceBinding> verts(4);
    std::vector<WoundSkinVertex> mesh(4);
    std::vector<SurfaceFace> faces{{{0,1,2},{}},{{0,2,3},{}}};
    const btVector3 points[]{{-.3f,-.3f,0},{.3f,-.3f,0},{.3f,.3f,0},{-.3f,.3f,0}};
    for(unsigned i=0;i<4;++i) {
        verts[i].anchors[0]={Chest,1,points[i],{0,0,1}};
        // The middle of the shirt gets half its influence from each bone.
        float weight=i==0 || i==3?.25f:.75f;
        mesh[i][0]={1,3,1-weight,points[i],{0,0,1}};
        mesh[i][1]={4,31,weight,points[i],{0,0,1}};
    }
    WoundPalette live;live.count=5;live.valid[1]=live.valid[4]=true;
    live.tags[1]=3;live.tags[4]=31;
    live.world[1].setIdentity();live.world[4].setIdentity();
    auto result=projectBulletPatch(verts,faces,pose,Chest,{0,0,.151f},{0,0,1},.065f,123,0,{.16f,.025f},&mesh);
    if(!result || result->detail.empty() || result->vertices.empty())return 1;
    auto& patch=*result;
    auto& skin=patch.skin;
    check(skin.active() && skin.stains.size()==patch.vertices.size() && skin.details.size()==patch.detail.size(),"both layers attached");
    check(skin.update(live),"initial pose");
    WoundLocation centre;
    check(skin.locate(skin.centre,centre) && centre.position.length()<.00001f,"contact corrected onto shirt");
    BulletLayerCache cloth,tissue;
    const auto draw=[&](bool detail) {
        return updateBulletLayer(detail?tissue:cloth,detail?patch.detail:patch.vertices,
            detail?patch.detailIndices:patch.indices,pose,Chest,0,4,123,detail,detail,true,&skin,patch.radius);
    };
    check(draw(false)==7 && draw(true)==7,"initial draw");
    check(skin.update(live) && !draw(false) && !draw(true),"resting palette cached");
    check(!cloth.kept.empty() && !tissue.kept.empty(),"visible triangles");
    float maxError=0, maxStandOff=0;
    for(unsigned k=0;k<120;++k) {
        float t=k/119.f;
        const btVector3 motion{.092f*t,.05f*t,.12f*t};
        live.world[4].setOrigin(motion);
        check(skin.update(live),"moving shirt");
        if(k)check((draw(false)&1) && (draw(true)&1),"independent node invalidates both layers");
        check(skin.locate(skin.centre,centre),"drip location valid");
        maxError=std::max(maxError,(centre.position-motion*.5f).length());
        for(unsigned layer=0;layer<2;++layer) {
            const auto& cache=layer?tissue:cloth;
            const auto& list=layer?patch.detail:patch.vertices;
            for(unsigned i=0;i<list.size();++i) {
                const auto p=surfacePosition(list[i].binding,pose);
                const auto expected=p+motion*(.5f+p.x()*(.5f/.6f));
                auto onSkin=cache.positions[i]-cache.normals[i]*list[i].lift;
                maxError=std::max(maxError,(expected-onSkin).length());
                maxStandOff=std::max(maxStandOff,(expected-cache.positions[i]).length());
            }
        }
    }
    check(maxError<.00001f && maxStandOff<.00165f,"barycentric samples and reduced depth bias");
    std::cout<<"120 poses, peak tracking error "<<maxError*1000<<" mm, peak draw offset "<<maxStandOff*1000<<" mm\n";
    live.world[4].setRotation(btQuaternion(btVector3(1,0,0),.65f));
    check(skin.update(live) && (draw(true)&1),"rotation without changing physical torso");
    const auto& d=tissue.normals[0];
    check(d.y()<-.2f && d.z()>.7f,"surface normal follows the shirt");
    live.valid[4]=false;
    check(!skin.update(live) && !skin.locate(skin.centre,centre),"hidden bone suppresses stale patch");
    live.valid[4]=true;live.tags[4]=77;
    check(!skin.update(live),"changed clothing hierarchy rejected");
    live.tags[4]=31;live.world[4].getOrigin().setZ(std::numeric_limits<float>::quiet_NaN());
    check(!skin.update(live),"bad pose suppressed");
    live.world[4].setIdentity();
    check(skin.update(live) && (draw(true)&1),"returns after valid frame");
    const auto angled=projectBulletPatch(verts,faces,pose,Chest,{0,0,.04f},{0,0,1},.065f,123,0,
        {.12f,.2f,{1.f,0,-1.f}},&mesh);
    check(angled && angled->onShotLine && (surfacePosition(angled->centre,pose)-btVector3(.04f,0,0)).length()<.0001f,
          "oblique hit follows the known shot line on the same shirt");
    const auto grazing=projectBulletPatch(verts,faces,pose,Chest,{0,0,.04f},{0,0,1},.065f,123,0,
        {.12f,.2f,{1.f,0,-.01f}},&mesh);
    check(grazing && !grazing->onShotLine && surfacePosition(grazing->centre,pose).length()<.0001f,
          "an out-of-range ray falls back to the local body surface");
    check(!projectBulletPatch(verts,faces,pose,Head,{0,0,.04f},{0,0,1},.065f,123,0,
        {.12f,.2f,{1.f,0,-1.f}},&mesh),"a shot cannot cross from the requested region to the chest");
    auto ordinary=projectBulletPatch(verts,faces,pose,Chest,{0,0,.04f},{0,0,1},.065f,123);
    check(ordinary && !ordinary->skin.active(),"NPC path has no player tracking");
    {
        // v0.81: NPCs, holes and streams on the same live cloth.
        std::vector<SurfaceBinding> wall;std::vector<WoundSkinVertex> cloth2;std::vector<SurfaceFace> weave;
        for(unsigned row=0;row<=12;++row)for(unsigned col=0;col<=6;++col) {
            const btVector3 at(-.3f+.1f*col,0,-.6f+.1f*row);
            SurfaceBinding v;v.anchors[0]={Chest,1,at,{0,-1,0}};wall.push_back(v);
            WoundSkinVertex w;w[0]={1,3,.5f,at,{0,-1,0}};w[1]={4,31,.5f,at,{0,-1,0}};cloth2.push_back(w);
            if(row==12 || col==6)continue;
            const auto i=static_cast<std::uint16_t>(row*7+col);
            weave.push_back({{i,static_cast<std::uint16_t>(i+1),static_cast<std::uint16_t>(i+8)},{}});
            weave.push_back({{i,static_cast<std::uint16_t>(i+8),static_cast<std::uint16_t>(i+7)},{}});
        }
        live.world[1].setIdentity();live.world[4].setIdentity();live.tags[4]=31;live.valid[4]=true;
        BulletProjectionOptions npc;npc.always=npc.raised=true;npc.shot={0,1,0};
        auto hole=projectBulletPatch(wall,weave,pose,Chest,{.02f,-.2f,.3f},{0,-1,0},.065f,9,0,npc,&cloth2);
        check(hole && hole->skin.active() && hole->detail[0].lift==.0008f && hole->vertices[0].lift==.002f,"NPC holes keep their raised lip");
        auto run=hole ? traceBloodStream(wall,weave,pose,hole->centre,Chest,.4f,5,0,&cloth2,&hole->centreRef) : std::nullopt;
        check(run && run->skin.active() && run->skin.stains.size()==run->path.size(),"a stream has one skin sample a point");
        if(run) {
            const btVector3 step{.1f,-.2f,.06f};live.world[4].setOrigin(step);
            check(run->skin.update(live) && hole->skin.update(live),"both follow the palette");
            std::vector<BloodStreamVertex> ribbon,still;std::vector<std::uint16_t> tri;
            check(buildBloodStream(*run,pose,4.f,0,Chest,300,ribbon,tri),"the run is drawn");
            auto rigid=*run;rigid.skin={};tri.clear();buildBloodStream(rigid,pose,4.f,0,Chest,300,still,tri);
            float error=ribbon.size()==still.size() ? 0.f : 1.f;
            for(std::size_t i=0;i<ribbon.size() && i<still.size();++i)error=std::max(error,float((ribbon[i].position-still[i].position-step*.5f).length()));
            check(error<.0001f,"and stays on the shirt that moved away from the body part");
            live.valid[4]=false;run->skin.update(live);ribbon.clear();tri.clear();
            check(buildBloodStream(*run,pose,4.f,0,Chest,300,ribbon,tri) && (ribbon[0].position-still[0].position).length()<.0001f,"an unreadable frame falls back to the body part");
            live.valid[4]=true;live.world[4].setIdentity();
        }
        // A crease whose normals cancel must not blank the wound.
        PlayerWoundSkin crease;std::vector<WoundSkinVertex> fold(3);
        for(unsigned i=0;i<3;++i)fold[i][0]={1,3,1,{i*.1f,0,0},{0,0,i==0 ? 1.f : i==1 ? -1.f : 0.f}};
        crease.centre={{0,1,2},{.5f,.5f,0}};
        WoundLocation at;
        check(crease.bind(fold) && crease.update(live) && crease.locate(crease.centre,at) && std::abs(at.normal.length()-1)<.001f,"cancelled normals still give a surface");
        const auto before=crease.revision();live.world[1].getOrigin().setX(.0001f);crease.update(live);
        check(crease.revision()==before,"trembling of a tenth of a millimetre is no movement");
        for(unsigned i=1;i<=20;++i){live.world[1].getOrigin().setX(.0001f*i);crease.update(live);}
        check(crease.revision()>before && crease.locate(crease.centre,at) && std::abs(at.position.x()-.052f)<.00025f,"yet slow movement is followed");
        live.world[1].setIdentity();
    }
    mesh[0][1].bone=MaxSkinBones;
    check(!projectBulletPatch(verts,faces,pose,Chest,{0,0,.04f},{0,0,1},.065f,123,0,{},&mesh),"out of range skin rejected");
    return ok?0:1;
}
