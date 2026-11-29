#ifndef WORLD_NPARTICLE_H_INCLUDED
#define WORLD_NPARTICLE_H_INCLUDED

#include <vector>
#include "../system/tform.h"
#include "../system/gfx.h"
#include "../vectors.h"

class NC_STACK_particle;
class NC_STACK_skeleton;
namespace UAskeleton { struct Data; };
struct area_arg_65;

namespace World
{

#ifdef UA_VR_ENABLED
// VR diorama: uniform scale of the view (room units per world unit) while the
// miniature is collected. Particle billboards are sized in view space, so they are
// scaled with it. 1 = the normal world view (Classic and every other frame).
extern float ParticleViewScale;
#endif

class ParticleSystem
{
public:
    
protected:
    struct Frak
    {
        NC_STACK_particle *pParticleGen = NULL;
        
        vec3d Pos;
        vec3d Vec;
        
        int32_t Age = 0;
        uint32_t Seed = 0; // reforge fx (UA_FX): per-particle spin; unused otherwise
        
        Frak(NC_STACK_particle *base, const vec3d& pos, const vec3d& vec, int32_t age = 0, uint32_t seed = 0)
        : pParticleGen(base), Pos(pos), Vec(vec), Age(age), Seed(seed) 
        {};
    };
    
public:
    ParticleSystem();
    
    void AddParticle(NC_STACK_particle *base, const vec3d& pos, const vec3d& vec, int32_t age = 0);
    
    void UpdateRender(area_arg_65 *rndrParams, int32_t delta);
    void Update(int32_t delta);                  // simulation only, once per tick
    void QueueRender(area_arg_65 *rndrParams);   // read-only: queue billboards for this view
    
    void Clear();
    
protected:
    void Render(Frak *p, float scale, area_arg_65 *rndrParams);
    
    
protected:
    // Contiguous storage, compacted once per update. Nothing adds particles
    // while it is iterated (_disableAdd), so no pointer outlives a growth.
    std::vector<Frak> _particles;
    
    bool _disableAdd = false;
    uint32_t _seedCounter = 0;
};
    
    
}

#endif