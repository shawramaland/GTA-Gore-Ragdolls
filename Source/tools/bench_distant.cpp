// v0.64 standalone solver workload. No game rendering or native queries.
#include "StandingPose.h"
#include "Ragdoll.h"
#include "RagdollPool.h"
#include "AdaptiveBudget.h"
#include <chrono>
#include <iostream>
#include <vector>
using namespace ragdoll;
struct Body {
    RagdollStage stage=RagdollStage::Running;
    std::unique_ptr<Ragdoll> physics;
    bool living=false;
    unsigned stillSince=0;
};
using ragdoll::fixture::standing;
using ragdoll::fixture::tips;
int main() {
    std::vector<double> costs[2];
    for(int trial=0;trial<14;++trial)for(int run=0;run<2;++run) {
        const int economy=(trial+run)%2;
        AdaptiveBudget budget;budget.lowProfile=economy;
        RagdollPool<Body,8,8> pool;
        for(int i=0;i<8;++i) {
            auto body=std::make_unique<Body>();
            const float turn=i*.785398f;
            Impact hit{ImpactKind::Gunshot,{std::sin(turn),std::cos(turn),0},{0,0,0},.35f,Chest};
            hit.stagger=true;
            body->physics=std::make_unique<Ragdoll>(standing(),btVector3(0,0,1),btVector3(0,0,0),hit,&tips);
            *pool.emptySlot()=std::move(body);
        }
        unsigned steps=0,lower=0;
        const auto start=std::chrono::steady_clock::now();
        for(unsigned frame=1;frame<=300;++frame) {
            const unsigned now=frame*1000/60;
            unsigned rank=0;
            for(auto& b:pool)if(b->physics) {
                auto& p=*b->physics;
                const auto& state=p.fallFeedback();
                const bool background=budget.distant(rank,100,false,now,state.velocity.length2(),
                    state.behaviour==Behaviour::Passive) && p.hasStaticSupport();
                ++rank; ++steps; lower+=background;
                p.setBackgroundSolver(background);
                p.advance(1.f/60);
                pool.retainIfSettled(*b,now,p.settled(),background ? 350u : 800u);
            }
        }
        const double ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
        if(trial>2)costs[economy].push_back(ms);
        if(trial==13)std::cout<<(economy?"LowProfile":"Standard")<<" solver updates "<<steps<<", reduced "<<lower<<", retained "<<8-pool.simulationCount()<<"\n";
    }
    for(int i:{0,1}) {
        auto& timings=costs[i];std::sort(timings.begin(),timings.end());
        std::cout<<(i?"LowProfile":"Standard")<<" median total CPU wall time over 11 trials (ms): "<<timings[5]<<"\n";
    }
}
