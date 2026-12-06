#version 300 es
precision highp float;
precision highp int;
layout(std140) uniform Resolve {
    vec4 sizes,flags,delta,forward,right,up,oldForward,oldRight,oldUp,boxDelta[12];
};
uniform sampler2D source,depth,history,oldDepth;
uniform bool cpuSource;
out vec4 image;

vec3 rgb(sampler2D tex,ivec2 p,ivec2 size){return texelFetch(tex,cpuSource?p:ivec2(p.x,size.y-1-p.y),0).rgb;}
int unpackDepth(sampler2D tex,ivec2 p,ivec2 size){
    ivec2 depthBytes=ivec2(rgb(tex,p,size).rg*255.0+.5);
    return depthBytes.x+(depthBytes.y<<8);
}
float luma(vec3 c){return dot(c,vec3(.25,.5,.25));}

vec2 sourceUV(vec2 p,ivec2 size){
    vec2 uv=p/vec2(size);
    if(!cpuSource)uv.y=1.0-uv.y;
    return uv;
}

vec3 linearSource(vec2 p,ivec2 size){
    return texture(source,sourceUV(p,size)).rgb;
}

vec3 spatial720(vec2 p,ivec2 size){
    vec3 center=linearSource(p,size);
    // Keep the sampling footprint fixed in source pixels as the camera moves.
    const vec2 diagonal=vec2(.55);
    const vec2 otherDiagonal=vec2(.55,-.55);
    vec3 neighborhood=(linearSource(p-diagonal,size)+linearSource(p+diagonal,size)+
                       linearSource(p-otherDiagonal,size)+linearSource(p+otherDiagonal,size))*.25;
    const vec2 horizontal=vec2(1.25,0);
    const vec2 vertical=vec2(0,1.25);
    vec3 outer=(linearSource(p-horizontal,size)+linearSource(p+horizontal,size)+
                linearSource(p-vertical,size)+linearSource(p+vertical,size))*.25;
    return mix(mix(neighborhood,outer,.32),center,.05+.18*flags.z);
}

bool reproject(vec2 p,ivec2 size,int sampleDepth,out vec2 projected,out float z,out float depthError){
    if(flags.y<.5)return false;
    int tag=sampleDepth&15;
    if(tag==0)return false;
    vec2 uv=(p-sizes.xy*.5)*flags.w;
    vec3 ray=forward.xyz+right.xyz*uv.x-up.xyz*uv.y;
    vec3 point=delta.xyz+ray*(float(sampleDepth>>4)/64.0);
    if(tag>=2 && tag<=13)point+=boxDelta[tag-2].xyz;
    z=dot(point,oldForward.xyz);
    if(z<=.05)return false;

    projected=sizes.xy*.5+vec2(dot(point,oldRight.xyz),-dot(point,oldUp.xyz))/(z*oldForward.w);
    vec2 low=projected-vec2(oldRight.w,oldUp.w);
    if(any(lessThan(low,vec2(0))) || any(greaterThanEqual(low,sizes.xy)) ||
       any(lessThan(projected,vec2(0))) || any(greaterThanEqual(projected,sizes.xy)))return false;
    int prev=unpackDepth(oldDepth,ivec2(low),size);
    depthError=abs(float(prev>>4)/64.0-z);
    return (prev&15)==tag;
}

vec3 temporal720(vec2 p,vec2 samplePos,ivec2 size,int sampleDepth){
    vec2 uv=sourceUV(samplePos,size),stepUV=.85/vec2(size);
    vec3 center=texture(source,uv).rgb;
    vec3 left=texture(source,uv-vec2(stepUV.x,0)).rgb;
    vec3 rightSample=texture(source,uv+vec2(stepUV.x,0)).rgb;
    vec3 top=texture(source,uv-vec2(0,stepUV.y)).rgb;
    vec3 bottom=texture(source,uv+vec2(0,stepUV.y)).rgb;
    vec3 current=mix((left+rightSample+top+bottom)*.25,center,.68+flags.z*.12);
    vec2 projected;
    float z,error;
    if(!reproject(p,size,sampleDepth,projected,z,error))return current;

    vec2 historyUV=projected/sizes.xy;
    vec3 old=texture(history,vec2(historyUV.x,1.0-historyUV.y)).rgb;
    vec3 lo=min(center,min(min(left,rightSample),min(top,bottom)));
    vec3 hi=max(center,max(max(left,rightSample),max(top,bottom)));
    float depthLimit=.065+.007*z;
    float depthWeight=1.0-smoothstep(depthLimit*.5,depthLimit*1.35,error);
    float colorWeight=1.0-smoothstep(.03,.13,abs(luma(old)-luma(current)));
    return mix(current,clamp(old,lo-.012,hi+.012),.80*depthWeight*colorWeight);
}

void main(){
    ivec2 size=ivec2(sizes.xy),limit=size-1;
    vec2 cell=vec2(gl_FragCoord.x,sizes.w-gl_FragCoord.y);
    vec2 p=cell*sizes.xy/sizes.zw;
    vec2 samplePos=p-vec2(forward.w,right.w);
    if(flags.x<.5 && sizes.w==720.0){
        image=vec4(spatial720(samplePos,size),1.0);
        return;
    }
    ivec2 pos=clamp(ivec2(samplePos),ivec2(0),limit);
    int sampleDepth=flags.x>.5?unpackDepth(depth,pos,size):0;
    if(flags.x>.5 && sizes.w==720.0){
        image=vec4(clamp(temporal720(p,samplePos,size,sampleDepth),0.0,1.0),1.0);
        return;
    }
    vec3 center=rgb(source,pos,size);
    vec3 left=rgb(source,ivec2(max(pos.x-1,0),pos.y),size);
    vec3 rightColor=rgb(source,ivec2(min(pos.x+1,limit.x),pos.y),size);
    vec3 c=center;
    int tag=sampleDepth&15;
    if(flags.x<.5 || tag==0){
        vec2 u=clamp(samplePos-.5,vec2(0),vec2(limit));
        ivec2 a=ivec2(u),b=min(a+1,limit);
        vec2 f=fract(u);
        c=mix(mix(rgb(source,a,size),rgb(source,ivec2(b.x,a.y),size),f.x),
              mix(rgb(source,ivec2(a.x,b.y),size),rgb(source,b,size),f.x),f.y);
    }else if(flags.y>.5){
        vec2 projected;
        float z,error;
        if(reproject(p,size,sampleDepth,projected,z,error) && error<.065+.007*z){
            ivec2 h=min(ivec2(projected*sizes.zw/sizes.xy),ivec2(sizes.zw)-1);
            vec3 old=texelFetch(history,ivec2(h.x,int(sizes.w)-1-h.y),0).rgb;
            float change=abs(luma(old)-luma(center));
            vec3 lo=min(center,min(left,rightColor)),hi=max(center,max(left,rightColor));
            if(change<.067)c=mix(c,clamp(old,lo-.012,hi+.012),change<.024?.64:.34);
        }
    }
    float sharp=abs(luma(left)-luma(rightColor))<.094?
        clamp((2.0*luma(c)-luma(left)-luma(rightColor))*.25*flags.z,-.04,.04):0.0;
    image=vec4(clamp(c+sharp,0.0,1.0),1.0);
}
