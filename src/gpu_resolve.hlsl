cbuffer Resolve : register(b0) {
    float4 sizes,flags,delta,forward,right,up,oldForward,oldRight,oldUp,boxDelta[12];
}
Texture2D<uint> source : register(t0);
Texture2D<uint> depth : register(t1);
Texture2D<uint> history : register(t2);
Texture2D<uint> oldDepth : register(t3);
RWTexture2D<uint> output : register(u0);

float3 rgb(uint c){return float3((c>>16)&255,(c>>8)&255,c&255)/255.0;}
float luma(float3 c){return dot(c,float3(.25,.5,.25));}

[numthreads(8,8,1)]
void main(uint3 coord:SV_DispatchThreadID){
    if(any(coord.xy>=uint2(sizes.zw)))return;
    float2 p=(coord.xy+.5)*sizes.xy/sizes.zw;
    float2 samplePos=p-float2(forward.w,right.w);
    int2 limit=int2(sizes.xy)-1;
    int2 pos=clamp(int2(samplePos),0,limit);
    float3 center=rgb(source.Load(int3(pos,0)));
    float3 left=rgb(source.Load(int3(max(pos.x-1,0),pos.y,0)));
    float3 rightColor=rgb(source.Load(int3(min(pos.x+1,limit.x),pos.y,0)));
    float3 c=center;
    uint sampleDepth=depth.Load(int3(pos,0)),tag=sampleDepth&15;
    if(flags.x<.5 || !tag){
        float2 u=clamp(samplePos-.5,0,float2(limit));
        int2 a=int2(u), b=min(a+1,limit);
        float2 f=frac(u);
        c=lerp(lerp(rgb(source.Load(int3(a,0))),rgb(source.Load(int3(b.x,a.y,0))),f.x),
               lerp(rgb(source.Load(int3(a.x,b.y,0))),rgb(source.Load(int3(b,0))),f.x),f.y);
    }else if(flags.y>.5){
        float2 uv=(p-sizes.xy*.5)*flags.w;
        float3 ray=forward.xyz+right.xyz*uv.x-up.xyz*uv.y;
        float3 positionInPreviousView=delta.xyz+ray*((sampleDepth>>4)/64.0);
        if(tag>=2 && tag<=13)positionInPreviousView+=boxDelta[tag-2].xyz;
        float z=dot(positionInPreviousView,oldForward.xyz);
        if(z>.05){
            float2 projected=sizes.xy*.5+float2(dot(positionInPreviousView,oldRight.xyz),-dot(positionInPreviousView,oldUp.xyz))/(z*oldForward.w);
            float2 low=projected-float2(oldRight.w,oldUp.w);
            if(all(low>=0)&&all(low<sizes.xy)&&all(projected>=0)&&all(projected<sizes.xy)){
                uint prev=oldDepth.Load(int3(int2(low),0));
                if((prev&15)==tag && abs((prev>>4)/64.0-z)<.065+.007*z){
                    int2 h=min(int2(projected*sizes.zw/sizes.xy),int2(sizes.zw)-1);
                    float3 old=rgb(history.Load(int3(h,0)));
                    float change=abs(luma(old)-luma(center));
                    float3 lo=min(center,min(left,rightColor)), hi=max(center,max(left,rightColor));
                    if(change<.067)c=lerp(c,clamp(old,lo-.012,hi+.012),change<.024?.64:.34);
                }
            }
        }
    }
    const float sharp=abs(luma(left)-luma(rightColor))<.094?
        clamp((2*luma(c)-luma(left)-luma(rightColor))*.25*flags.z,-.04,.04):0;
    uint3 v=uint3(saturate(c+sharp)*255+.5);
    output[coord.xy]=(v.r<<16)|(v.g<<8)|v.b;
}

