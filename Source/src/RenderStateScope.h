#pragma once
#include <array>
#include <cstdint>

namespace ragdoll {
// Restore only states the active renderer can report. Raster pointers and
// enum/boolean values use the same pointer-sized RW state representation.
template<std::size_t N,class Getter,class Setter>
class RenderStateScope {
    std::array<unsigned,N> states_;
    std::array<std::uintptr_t,N> values_{};
    std::array<bool,N> valid_{};
    Setter set_;
public:
    RenderStateScope(const std::array<unsigned,N>& states,Getter get,Setter set):states_(states),set_(set) {
        for(std::size_t i=0;i<N;++i)valid_[i]=get(states_[i],&values_[i])!=0;
    }
    ~RenderStateScope(){for(std::size_t i=0;i<N;++i)if(valid_[i])set_(states_[i],reinterpret_cast<void*>(values_[i]));}
    RenderStateScope(const RenderStateScope&)=delete;
    RenderStateScope& operator=(const RenderStateScope&)=delete;
};
}
