#pragma once
namespace ragdoll {
// Each private surface keeps its geometry creation reference in addition to
// the atomic's reference. Reassigning the same geometry can release the old
// atomic reference before adding the new one; a borrowed pointer is unsafe.
// Detach/destroy the atomic first, frame next, creation reference last.
template<class Atomic,class Frame,class Geometry,class API>
void releasePrivateSurface(Atomic*& atomic,Frame*& frame,Geometry*& geometry,API api) {
    if(atomic){api.detach(atomic);api.destroyAtomic(atomic);atomic=nullptr;}
    if(frame){api.destroyFrame(frame);frame=nullptr;}
    if(geometry){api.destroyGeometry(geometry);geometry=nullptr;}
}
}
