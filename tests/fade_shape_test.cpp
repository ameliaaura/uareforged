// View shape fade rewrite (src/system/fade_shape.h). No GL:
//   c++ -std=c++14 -Wall -Isrc tests/fade_shape_test.cpp -o /tmp/fst && /tmp/fst
#include "system/fade_shape.h"

#include <cstdio>
#include <string>

static int checks = 0, failures = 0;
#define CHECK(cond) do { checks++; if ( !(cond) ) { std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

static int Count(const std::string &s, const std::string &w)
{
    int n = 0;
    for (size_t q = s.find(w); q != std::string::npos; q = s.find(w, q + w.size()))
        n++;
    return n;
}

int main()
{
    // the standard vertex shader's two fade terms, a V2-style term and the atmosphere haze
    std::string vs =
        "layout(std140) uniform Parameters { mat4 MProj; mat4 MView; vec3 Fog; vec3 AlphaFog; };\n"
        "void main() {\n"
        "float fg = clamp((tformed.z - Fog.y) / Fog.z, 0.0, 1.0);\n"
        "clr.w *= 1.0 - clamp((tformed.z - AlphaFog.y) / AlphaFog.z, 0.0, 1.0);\n"
        "fogMul = 1.0 - clamp((tformed.z - Fog.y) / Fog.z, 0.0, 1.0);\n"
        "float nh = AtmFog.z * clamp((tformed.z - AtmFog.x) * AtmFog.y, 0.0, 1.0);\n"
        "gl_Position = MProj * tformed; float d = tformed.z * 2.0;\n}\n";
    std::string v = vs;
    CHECK(FadeShape::Rewrite(v) == 4);
    CHECK(Count(v, "(tformed.z - ") == 0);                 // every fade term rewritten
    CHECK(Count(v, "uaEyeDist(tformed.xyz)") == 4);
    CHECK(Count(v, "float uaEyeDist(vec3 p)") == 1);                    // helper added once
    CHECK(v.find("float uaEyeDist(") < v.find("void main("));             // before main, after the block
    CHECK(v.find("float uaEyeDist(") > v.find("mat4 MView"));
    CHECK(Count(v, "(Fog.x > 1.5)") == 2);
    CHECK(Count(v, "(AlphaFog.x > 1.5)") == 1);
    CHECK(Count(v, "- AtmFog.x)") == 1);
    CHECK(v.find("float d = tformed.z * 2.0;") != std::string::npos);   // other uses untouched
    std::string again = v;
    CHECK(FadeShape::Rewrite(again) == 0 && again == v);  // idempotent
    std::string none = "void main() { fragColor = vec4(1.0); }";
    std::string n2 = none;
    CHECK(FadeShape::Rewrite(n2) == 0 && n2 == none);     // shaders without a fade are left as they are
    // with the flags at 1 (depth) the rewritten term is the old expression: (cond ? a : tformed.z)
    CHECK(v.find("((Fog.x > 1.5) ? uaEyeDist(tformed.xyz) : tformed.z) - Fog.y") != std::string::npos);
    std::printf("fade_shape: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
