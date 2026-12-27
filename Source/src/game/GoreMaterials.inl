// The private geometry retains these materials and their texture references.
// Native pedestrian fading cannot change the detached surface's opacity.
struct GoreMaterials {
    std::vector<GoreMaterial*> entries;
    ~GoreMaterials() {
        if (goreRwLive()) for (auto* material : entries)
            address<int __cdecl(GoreMaterial*)>(goreMatDestroy)(material);
    }
    bool copy(const GoreGeometryData& source) {
        for (int i = 0; i < source.materialCount; ++i) {
            auto* material = address<GoreMaterial* __cdecl()>(goreMatCreate)();
            if (!material) return false;
            entries.push_back(material);
            material->color = source.materials[i]->color;
            material->color.a = 255;
            material->surfaceProps = source.materials[i]->surfaceProps;
            auto* texture = source.materials[i]->texture;
            if (texture && !address<GoreMaterial* __cdecl(GoreMaterial*,void*)>(woundMaterialTexture)(material,texture))
                return false;
        }
        return true;
    }
};

