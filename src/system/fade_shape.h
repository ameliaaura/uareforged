#ifndef UA_FADE_SHAPE_H
#define UA_FADE_SHAPE_H

// View shape (Options > Graphics, gfxsettings.h): the desktop shaders' distance fade can be
// measured by the true distance from the viewer (round, as the original engine's per-vertex
// fade: skeleton.cpp PolyVertex[i].length()) or by view depth (wide: the visible edge is a
// straight line across the view). Every fade term in the shaders has the form
// "(tformed.z - Fog.y)", "(tformed.z - AlphaFog.y)" or "(tformed.z - AtmFog.x)"; this rewrites
// each to pick the distance at run time from Fog.x / AlphaFog.x (2 = true distance, 1 = depth,
// 0 = off), so a change needs no shader rebuild. Pure text, unit-tested
// (tests/fade_shape_test.cpp). Desktop only: the Quest (GLES) keeps its shaders.

#include <string>
#include <string.h>

namespace FadeShape
{

// Round: the true eye-space distance. The camera's rotation rows 0 and 1 carry the screen aspect
// correction (GFXEngine::matrixAspectCorrection, unequal X/Y factors at 16:9), so tformed's x and y
// are scaled; dividing them by row 0's and row 1's length relative to row 2's (unscaled) undoes it
// (a uniform model scale cancels out), so equal distances fade equally at any aspect.
static const char kEyeDistFn[] =
    "float uaEyeDist(vec3 p)\n"
    "{\n"
    "    float l0 = max(length(vec3(MView[0][0], MView[1][0], MView[2][0])), 1e-6);\n"
    "    float l1 = max(length(vec3(MView[0][1], MView[1][1], MView[2][1])), 1e-6);\n"
    "    float l2 = max(length(vec3(MView[0][2], MView[1][2], MView[2][2])), 1e-6);\n"
    "    return length(vec3(p.x * (l2 / l0), p.y * (l2 / l1), p.z));\n"
    "}\n";

// Returns the number of fade terms rewritten (the helper is added before main() when any is).
inline int Rewrite(std::string &src)
{
    static const char *const kFrom[] = {"(tformed.z - Fog.y)", "(tformed.z - AlphaFog.y)", "(tformed.z - AtmFog.x)"};
    static const char *const kTo[] = {"(((Fog.x > 1.5) ? uaEyeDist(tformed.xyz) : tformed.z) - Fog.y)",
                                      "(((AlphaFog.x > 1.5) ? uaEyeDist(tformed.xyz) : tformed.z) - AlphaFog.y)",
                                      "(((Fog.x > 1.5 || AlphaFog.x > 1.5) ? uaEyeDist(tformed.xyz) : tformed.z) - AtmFog.x)"};
    int n = 0;
    for (int i = 0; i < 3; i++)
        for (size_t q = src.find(kFrom[i]); q != std::string::npos; q = src.find(kFrom[i], q + strlen(kTo[i])))
        {
            src.replace(q, strlen(kFrom[i]), kTo[i]);
            n++;
        }
    if ( n > 0 && src.find("float uaEyeDist(") == std::string::npos )
    {
        const size_t m = src.find("void main(");
        if ( m != std::string::npos )
            src.insert(m, kEyeDistFn);
    }
    return n;
}
}

#endif
