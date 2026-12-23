/* Benchmark only, with the local synthetic fixture. No rendering, image
 * decompression, scene conversion, or application startup. */
#include <assert.h>
#include <math.h>
#include <string.h>

#ifdef WITH_ASSIMP
#include <assimp/cimport.h>
#include <assimp/scene.h>

int main(void)
{
    const struct aiScene *s = aiImportFile("material.glb", 0);
    assert(s && s->mNumMeshes == 1 && s->mMeshes[0]->mNumFaces == 1);
    const struct aiMaterial *m = s->mMaterials[s->mMeshes[0]->mMaterialIndex];
    struct aiColor4D color;
    float metal, rough;
    assert(aiGetMaterialColor(m, AI_MATKEY_BASE_COLOR, &color) == aiReturn_SUCCESS);
    assert(aiGetMaterialFloatArray(m, AI_MATKEY_METALLIC_FACTOR, &metal, NULL) == aiReturn_SUCCESS);
    assert(aiGetMaterialFloatArray(m, AI_MATKEY_ROUGHNESS_FACTOR, &rough, NULL) == aiReturn_SUCCESS);
    assert(fabsf(color.g - .75f) < .001f && fabsf(metal - .3f) < .001f && fabsf(rough - .6f) < .001f);
    assert(aiGetMaterialTextureCount(m, aiTextureType_BASE_COLOR) == 1);
    assert(s->mNumTextures == 1 && !s->mTextures[0]->mHeight &&
           !memcmp(s->mTextures[0]->pcData, "\x89PNG", 4));
    aiReleaseImport(s);
}
#else
#define CGLTF_IMPLEMENTATION
#include "../cgltf.h"

int main(void)
{
    cgltf_options opt = {0};
    cgltf_data *s = NULL;
    assert(cgltf_parse_file(&opt, "material.glb", &s) == cgltf_result_success);
    assert(cgltf_load_buffers(&opt, s, "material.glb") == cgltf_result_success);
    assert(cgltf_validate(s) == cgltf_result_success);
    assert(s->meshes_count == 1 && s->meshes[0].primitives[0].indices->count == 3);
    const cgltf_pbr_metallic_roughness *m =
        &s->meshes[0].primitives[0].material->pbr_metallic_roughness;
    assert(fabsf(m->base_color_factor[1] - .75f) < .001f &&
           fabsf(m->metallic_factor - .3f) < .001f && fabsf(m->roughness_factor - .6f) < .001f);
    const cgltf_image *img = m->base_color_texture.texture->image;
    assert(!memcmp(cgltf_buffer_view_data(img->buffer_view), "\x89PNG", 4));
    cgltf_free(s);
}
#endif
