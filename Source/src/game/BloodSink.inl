// Triangles gathered from many small meshes, sent in a few large calls. v0.76
// sent every tile, layer by layer, on its own: about a thousand calls a frame.
struct BloodSink {
    std::vector<BulletImVertex> vertices;std::vector<std::uint16_t> indices;
    struct Part {unsigned vertex=0,index=0;};std::vector<Part> parts;
    void clear(){vertices.clear();indices.clear();parts.clear();}
    // Opens room for one mesh and returns the first index it may use.
    std::uint16_t open(std::size_t count) {
        if(parts.empty() || vertices.size()-parts.back().vertex+count>3000u)parts.push_back({static_cast<unsigned>(vertices.size()),static_cast<unsigned>(indices.size())});
        return static_cast<std::uint16_t>(vertices.size()-parts.back().vertex);
    }
    void send(unsigned flags) {
        for(std::size_t i=0;i<parts.size();++i) {
            const unsigned v=parts[i].vertex,n=(i+1<parts.size() ? parts[i+1].vertex : static_cast<unsigned>(vertices.size()))-v;
            const unsigned f=parts[i].index,m=(i+1<parts.size() ? parts[i+1].index : static_cast<unsigned>(indices.size()))-f;
            if(!n || !m)continue;
            if(address<void* __cdecl(BulletImVertex*,unsigned,RwMatrix*,unsigned)>(bulletImTransform)(vertices.data()+v,n,nullptr,flags)) {
                ragdoll::inTriangleParts(static_cast<int>(m),[&](int from,int some){address<int __cdecl(unsigned,const std::uint16_t*,int)>(bulletImRender)(3u,indices.data()+f+from,some);});
                address<int __cdecl()>(bulletImEnd)();
            }
        }
    }
};
