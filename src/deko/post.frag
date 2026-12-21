#version 450
layout(binding=0) uniform sampler2D src;
layout(binding=1) uniform sampler2D aux;
layout(binding=2) uniform sampler2D lookupTex;
layout(std140,binding=1) uniform Scene {
    mat4 inverseCamera;
    vec4 frame; // guest width, height, depth range, RCAS strength
    vec4 reproject[3]; // scene pixel and depth to last frame's u*w, v*w, w
    vec4 reserved;
    vec4 motion; // blur strength, scene width, scene height, unused
    vec4 riders[4]; // UV offsets, already scaled by the strength
};
layout(location=0) out vec4 result;
#define sizePx vec2(textureSize(src,0))
#define stepPx (1.0 / sizePx)
#ifdef EASU
#define A_GPU 1
#define A_GLSL 1
#define FSR_EASU_F 1
#include "ffx_a.h"
#include "ffx_fsr1.h"
vec4 FsrEasuRF(vec2 uv) { return textureGather(src,uv,0); }
vec4 FsrEasuGF(vec2 uv) { return textureGather(src,uv,1); }
vec4 FsrEasuBF(vec2 uv) { return textureGather(src,uv,2); }
#endif

#ifdef MOTION
// Tags follow depth-writing geometry. A rival uses its own projected
// velocity, while stationary geometry follows the previous camera.
// Point samples of the same R8 image can be compared without decoding
// the rider index at every tap. Keep bilinear filtering on color only.
float rider(vec2 uv) { return textureLod(lookupTex,uv,0).r; }
vec4 blurTap(vec2 q, float tag, float z, float scale) {
    // 1 - smoothstep(0.08, 0.3, relative depth), with the range folded in.
    float t=clamp(abs(textureLod(aux,q,0).r-z)*scale-0.08/0.22,0.0,1.0);
    float weight=rider(q)==tag ? 1.0-t*t*(3.0-2.0*t) : 0.0;
    return vec4(textureLod(src,q,0).rgb,1.0)*weight;
}
vec4 motionBlur(vec2 uv) {
    vec4 base=textureLod(src,uv,0);
    float tag=rider(uv);
    if (tag>7.5/255.0) return base;
    float z=textureLod(aux,uv,0).r;
    vec2 delta;
    if (tag>0.0) {
        int index=int(tag*255.0+0.5);
        vec4 v=riders[index>>1];
        delta=(index&1)==0?v.xy:v.zw;
    } else {
        vec4 p=vec4(gl_FragCoord.xy,z-1.0,1.0);
        float w=dot(reproject[2],p);
        if (w<=1e-6) return base;
        delta=(uv-vec2(dot(reproject[0],p),dot(reproject[1],p))/w)*motion.x;
    }
    vec2 pixels=delta*motion.yz;
    float length2=dot(pixels,pixels);
    if(length2<0.7*0.7) return base;
    if(length2>14.0*14.0) delta*=14.0*inversesqrt(length2);
    // UAM keeps a variable-trip loop, including its divisions, per pixel.
    // Build one shader per quality, sharing the first three taps.
    float scale=(1.0/0.22)/max(1.0-z,1e-5);
#ifdef LOW
    delta*=1.0/3.0;
#else
    delta*=1.0/5.0;
#endif
    vec4 sum=vec4(base.rgb,1.0);
    sum+=blurTap(uv-delta,tag,z,scale);
    sum+=blurTap(uv-delta*2.0,tag,z,scale);
    sum+=blurTap(uv-delta*3.0,tag,z,scale);
#ifndef LOW
    sum+=blurTap(uv-delta*4.0,tag,z,scale);
    sum+=blurTap(uv-delta*5.0,tag,z,scale);
#endif
    return vec4(sum.rgb/sum.a,base.a);
}
#endif

#ifdef SMAA
#define SMAA_GLSL_4 1
#define SMAA_PRESET_MEDIUM 1
#define SMAA_RT_METRICS vec4(stepPx, sizePx)
#include "SMAA.hlsl"
#endif

#ifdef OCCLUSION
// Reconstruct eye-relative positions in centimetres, as in scene_common.glsl.
vec3 position(vec2 uv) {
    float z = textureLod(src, uv, 0).r;
    vec4 q = inverseCamera * vec4(uv * frame.xy, (z - 1.0) * frame.z, 1.0);
    return q.xyz / max(q.w, 1e-8);
}
vec3 shorter(vec3 a, vec3 b) { return dot(a,a) < dot(b,b) ? a : b; }

float visibility(vec2 uv) {
    if (textureLod(src,uv,0).r >= 1.0) return 1.0;
    vec3 p = position(uv);
    vec3 x = shorter(position(uv+vec2(stepPx.x,0))-p, p-position(uv-vec2(stepPx.x,0)));
    vec3 y = shorter(position(uv+vec2(0,stepPx.y))-p, p-position(uv-vec2(0,stepPx.y)));
    vec3 normal = cross(x,y);
    normal *= -sign(dot(normal,p)) * inversesqrt(max(dot(normal,normal),1e-10));
    float radius = clamp(90.0 / max(length(y),0.1), 3.0, 32.0);
    float sum = 0.0;
    vec2 dir = vec2(1,0);
    for (int i=0; i<8; ++i) {
        vec2 delta = round(dir * (2.0 + radius * (float(i)+1.0)/8.0));
        vec3 v = position(uv + delta*stepPx) - p;
        float d2 = max(dot(v,v),0.01);
        sum += max(dot(normal,v)*inversesqrt(d2)-0.09,0.0)*max(1.0-d2/10000.0,0.0);
        dir = mat2(-0.73737,0.67549,-0.67549,-0.73737)*dir;
    }
    return max(0.55,1.0-0.21*sum);
}
#endif

#ifdef SHARPEN
// Robust contrast-adaptive sharpening. Limit the negative lobe per channel
// against the darkest and brightest neighbours to avoid clipping on snow.
vec3 rcas(vec2 uv, vec3 mid) {
    vec3 n = textureOffset(src,uv,ivec2(0,-1)).rgb;
    vec3 s = textureOffset(src,uv,ivec2(0, 1)).rgb;
    vec3 w = textureOffset(src,uv,ivec2(-1,0)).rgb;
    vec3 e = textureOffset(src,uv,ivec2( 1,0)).rgb;
    vec3 lo = min(min(n,s),min(w,e)), hi = max(max(n,s),max(w,e));
    vec3 limit = max(-min(lo,mid)/max(4.0*hi,vec3(1e-5)),
                     (max(hi,mid)-1.0)/max(4.0-4.0*lo,vec3(1e-5)));
    float lobe = clamp(max(limit.r,max(limit.g,limit.b)),-0.1875,0.0)*frame.w;
    return (mid + lobe*(n+s+w+e))/(1.0+4.0*lobe);
}
#endif

void main() {
#if defined(MOTION)
    vec2 uv = gl_FragCoord.xy / motion.yz;
#elif defined(SHARPEN)
    // Sharpening always follows the return to the native target.
    vec2 uv = gl_FragCoord.xy / vec2(1280,720);
#else
    vec2 uv = gl_FragCoord.xy*stepPx;
#endif
#ifdef EASU
    uvec4 a,b,c,d;
    FsrEasuCon(a,b,c,d,sizePx.x,sizePx.y,sizePx.x,sizePx.y,1280.0,720.0);
    vec3 color;
    FsrEasuF(color,uvec2(gl_FragCoord.xy),a,b,c,d);
    result=vec4(color,1.0);
#elif defined(UPSCALE)
    result=texture(src,gl_FragCoord.xy/vec2(1280,720));
#elif defined(MOTION)
    result=motionBlur(uv);
#elif defined(OCCLUSION)
    result = vec4(visibility((floor(gl_FragCoord.xy)*2.0+0.5)*stepPx));
#elif defined(COMPOSITE)
    vec4 c = texture(src,uv);
    result = vec4(c.rgb*texture(aux,uv).r,c.a);
#elif defined(EDGES)
    vec4 offsets[3];
    SMAAEdgeDetectionVS(uv,offsets);
    result = vec4(SMAALumaEdgeDetectionPS(uv,offsets,src),0,1);
#elif defined(WEIGHTS)
    vec4 offsets[3];
    vec2 pixel;
    SMAABlendingWeightCalculationVS(uv,pixel,offsets);
    result = SMAABlendingWeightCalculationPS(uv,pixel,offsets,src,aux,lookupTex,vec4(0));
#elif defined(BLEND)
    vec4 offsets;
    SMAANeighborhoodBlendingVS(uv,offsets);
    result = SMAANeighborhoodBlendingPS(uv,offsets,src,aux);
#elif defined(SHARPEN)
    vec4 c = texture(src,uv);
    result = vec4(rcas(uv,c.rgb),c.a);
#endif
}
