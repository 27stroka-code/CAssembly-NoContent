struct Triangle { float4 a,e1,e2,n,color; };
cbuffer Frame : register(b0) {
    float4 camera,forward,right,up,roomLo,roomHi,avatarLo,avatarHi,decor,view;
    int4 counts;
    float4 boxLo[12],boxHi[12],boxColor[12],lampAt[4],lampColor[4],patchAt[2],bounce[2];
    Triangle tri[24];
}
Texture2D<float> concrete : register(t0);
Texture2D<float4> roomConcrete : register(t1);
SamplerState roomSampler : register(s0);
RWTexture2D<uint> pixels : register(u0);
RWTexture2D<uint> metadata : register(u1);
static const float3 patchN[2]={float3(0,0,-1),float3(-1,0,0)};
static const float3 patchRGB[2]={float3(.72,.16,.055),float3(.045,.52,.55)};
struct Hit {float t; float3 n,color; uint kind,surface;};
Hit hit(float t,float3 n,float3 c,uint k){Hit h={t,n,c,k,1};return h;}
float3 inverse(float3 d){
    return (float3(d.x<0?-1:1,d.y<0?-1:1,d.z<0?-1:1))/max(abs(d),1.e-7);
}
bool slab(float3 o,float3 inv,float3 lo,float3 hi,out float enter,out float leave){
    float3 a=(lo-o)*inv,b=(hi-o)*inv;
    float3 n=min(a,b), f=max(a,b);
    enter=max(max(n.x,n.y),n.z);leave=min(min(f.x,f.y),f.z);
    return enter<=leave;
}
float3 normal(float3 p,float3 lo,float3 hi){
    float3 a=abs(p-lo),b=abs(p-hi);
    float3 d=min(a,b);
    if(d.x<=d.y && d.x<=d.z)return float3(a.x<=b.x?-1:1,0,0);
    if(d.y<=d.z)return float3(0,a.y<=b.y?-1:1,0);
    return float3(0,0,a.z<=b.z?-1:1);
}
bool originalRoom(){return (counts.w&32)!=0;}
float3 fixtureHalf(int part){return part==0?float3(.475,.07,.475):float3(.39,.0125,.39);}
float3 fixtureCenter(int part){return float3(0,roomHi.y-(part==0?.07:.155),0);}
bool band(float x,float a,float b){return x>=a && x<=b;}
Hit trace(float3 o,float3 d,bool avatar){
    float e,t;
    float3 inv=inverse(d);
    bool roomHit=slab(o,inv,roomLo.xyz,roomHi.xyz,e,t)&&t>0;
    bool roof=(counts.w&8)!=0;
    if(!roomHit&&roof)return hit(0,float3(0,1,0),0,1);
    float3 p=o+d*t;
    float3 n=-normal(p,roomLo.xyz,roomHi.xyz);
    bool sky=!roomHit||(!roof&&n.y<0);
    float nearest=sky?1e20:t;
    int fixture=-1;
    if(originalRoom() && roof) for(int part=0;part<2;part++){
        float3 halfExtent=fixtureHalf(part),center=fixtureCenter(part);
        float a,b;
        if(slab(o,inv,center-halfExtent,center+halfExtent,a,b)&&a>.001&&a<nearest){
            nearest=a;
            fixture=part;
        }
    }
    int box=-1,face=-1;
    [loop] for(int i=0;i<counts.x;i++){
        float a,b;
        if(!slab(o,inv,boxLo[i].xyz,boxHi[i].xyz,a,b))continue;
        a=a>.001?a:b;
        if(a>=.001&&a<nearest){box=i;nearest=a;}
    }
    if(avatar && counts.z && slab(o,inv,avatarLo.xyz,avatarHi.xyz,e,t) && t>0 && e<nearest){
        [loop] for(int j=0;j<counts.z;j++){
            float3 c=cross(d,tri[j].e2.xyz);
            float det=dot(tri[j].e1.xyz,c);
            if(abs(det)<1.e-7)continue;
            float invdet=1/det;
            float3 s=o-tri[j].a.xyz;
            float u=dot(s,c)*invdet;
            if(u<0 || u>1)continue;
            float3 q=cross(s,tri[j].e1.xyz);
            float v=dot(d,q)*invdet;
            if(v<0 || u+v>1)continue;
            float dist=dot(tri[j].e2.xyz,q)*invdet;
            if(dist>=.0001&&dist<nearest){face=j;nearest=dist;}
        }
    }
    if(face>=0){
        float3 f=tri[face].n.xyz;
        Hit h=hit(nearest,dot(f,d)<0?f:-f,tri[face].color.xyz,1);h.surface=0;return h;
    }
    if(box>=0){
        Hit h=hit(nearest,normal(o+d*nearest,boxLo[box].xyz,boxHi[box].xyz),boxColor[box].xyz,1);
        h.surface=box+2;return h;
    }
    if(fixture>=0){
        float3 halfExtent=fixtureHalf(fixture),center=fixtureCenter(fixture);
        Hit surface=hit(nearest,normal(o+d*nearest,center-halfExtent,center+halfExtent),
                        float3(.012,.017,.025),fixture==0?1u:6u);
        surface.surface=0u;
        return surface;
    }
    if(sky)return hit(0,float3(0,1,0),0,5);
    if(originalRoom()){
        if(n.z>.5 && abs(p.x)<=decor.x && band(p.y,decor.y,decor.z)){
            bool glass=abs(p.x)<=decor.x-decor.w && band(p.y,decor.y+decor.w,decor.z-decor.w);
            return hit(nearest,n,float3(.023,.028,.036),glass?3:1);
        }
        return hit(nearest,n,float3(1,1,1),0);
    }
    p*=decor.xyz;
    if(n.z<0){
        if(band(p.x,-6.9,-4.4)&&band(p.y,.70,3))return hit(nearest,n,patchRGB[0],2);
        if(band(p.x,2.0,5.65)&&band(p.y,.38,3.45))
            return hit(nearest,n,float3(.11,.13,.15),band(p.x,2.08,5.57)&&band(p.y,.46,3.37)?3:1);
    }
    if(n.x<0&&band(p.z,4.2,6.9)&&band(p.y,.7,3))return hit(nearest,n,patchRGB[1],2);
    if(n.y<0&&band(p.x,-3.25,-1.55)&&band(p.z,2.1,2.7))return hit(nearest,n,float3(1,.79,.55),4);
    if(n.y<0&&band(p.x,3.3,4.7)&&band(p.z,-4.7,-4.42))return hit(nearest,n,float3(.58,.75,1),4);
    return hit(nearest,n,n.y>0?float3(.32,.33,.35):float3(.45,.45,.43),0);
}
bool blocked(float3 p,float3 q){
    if(!counts.x)return false;
    float3 inv=inverse(q-p);
    [loop] for(int i=0;i<counts.x;i++){
        float a,b;
        if(slab(p,inv,boxLo[i].xyz,boxHi[i].xyz,a,b)&&a<.995&&b>.001)return true;
    }
    return false;
}
float3 shade(Hit h,float3 o,float3 d){
    if(h.kind==6)return float3(.52,.70,.88);
    if(h.kind==5)return float3(.23,.40,.61);
    if(h.kind==4)return h.color*(3.8*view.w);
    if(h.kind==3)return float3(.055,.065,.079);
    float3 p=o+d*h.t, biased=p+h.n*.004;
    float3 light=(originalRoom()?float3(.027,.032,.037):float3(.072,.076,.084))*view.w;
    [loop] for(int i=0;i<counts.y;i++){
        float3 delta=lampAt[i].xyz-p;
        float nd=dot(h.n,delta);
        if(nd>0&&!blocked(biased,lampAt[i].xyz)){
            float r2=dot(delta,delta);
            if(lampAt[i].w>0.0){
                float invDistance=rsqrt(r2);
                if(originalRoom() && i==0){
                    float cone=smoothstep(roomLo.w,roomHi.w,delta.y*invDistance);
                    float ratio=r2*lampColor[i].w;
                    light+=float3(.23,.257,.303)*lampColor[i].xyz*(lampAt[i].w*nd*invDistance*cone*max(0.0,1.0-ratio*ratio)/r2);
                }else light+=lampColor[i].xyz*(lampAt[i].w*nd*invDistance/(r2+.7));
            }
        }
    }
    float ceilingFill=0.0;
    if((counts.w&10)==10 && originalRoom()){
        if(h.n.y<-.5){
            float edge=min(min(p.x-roomLo.x,roomHi.x-p.x),min(p.z-roomLo.z,roomHi.z-p.z));
            ceilingFill=.28+.72*smoothstep(0.0,1.8,edge);
        }else if(abs(h.n.y)<.5)ceilingFill=.28*smoothstep(roomHi.y-1.4,roomHi.y,p.y);
        light+=float3(.026,.030,.036)*view.w*ceilingFill;
    }
    if(counts.w&2) [unroll] for(int j=0;j<2;j++){
        float3 delta=patchAt[j].xyz-p;
        float receive=dot(h.n,delta),emit=-dot(originalRoom()?float3(0,1,0):patchN[j],delta);
        if(receive>0&&emit>0&&!blocked(biased,patchAt[j].xyz)){
            float r2=dot(delta,delta);
            light+=bounce[j].xyz*clamp((5.75/3.141593)*receive*emit/(r2*(r2+.85)),0,.65)*(1.0+1.3*ceilingFill);
        }
    }
    float tex=1;
    if(h.kind==0 && originalRoom()){
        float footprint=max(.004,h.t*view.z/max(.14,abs(dot(d,h.n))));
        float u=abs(h.n.x)>.5?roomHi.z-p.z:p.x-roomLo.x;
        float v=h.n.y>.5?p.z-roomLo.z:h.n.y<-.5?roomHi.z-p.z:roomHi.y-p.y;
        float2 uv=float2(u,v)*.5;
        return light*roomConcrete.SampleLevel(roomSampler,uv,clamp(floor(log2(footprint*256.0)),0.0,9.0)).rgb;
    }
    if(h.kind==0){
        float footprint=max(.004,h.t*view.z*.5/max(.14,abs(dot(d,h.n))));
        float2 uv=float2(abs(h.n.x)>.5?p.z:p.x,abs(h.n.y)>.5?p.z:p.y)+16;
        float2 tile=uv*.5;
        float2 seam=tile-int2(tile), dist=min(seam,1-seam);
        float groove=saturate((.009+footprint*.5-min(dist.x,dist.y))/footprint);
        float sampleValue=concrete.Load(int3(int2(uv*61)&127,0));
        tex=lerp(sampleValue,1,clamp(footprint*5,0,.7))*(1-.21*groove*saturate(.02/footprint));
    }
    return light*h.color*tex;
}
float3 pineGrade(float3 radiance){
    float3 exposed=max(radiance,0)*.95;
    float3 shoulder=exposed*rsqrt(1+exposed*exposed);
    float3 rgb=pow(shoulder,(1.10+.20*sqrt(shoulder))/2.2);
    float low=min(rgb.r,min(rgb.g,rgb.b));
    float high=max(rgb.r,max(rgb.g,rgb.b));
    float mid=(low+high)*.5;
    float response=(1-(high-low))*(1-high)*(rgb.r+rgb.g+rgb.b)*(5.0/3.0);
    float chroma=(1+.85*response)*(1-.06375*(1-mid));
    return saturate(mid+(rgb-mid)*chroma);
}

[numthreads(8,8,1)]
void main(uint3 cell:SV_DispatchThreadID){
    if(cell.x>=uint(view.x)||cell.y>=uint(view.y))return;
    float3 o=camera.xyz;
    float3 d=forward.xyz+up.xyz*((view.y*.5-cell.y-.5-forward.w)*view.z)+right.xyz*((cell.x+.5+camera.w-view.x*.5)*view.z);
    Hit h=trace(o,d,(counts.w&1)!=0);
    float3 color;
    if(h.kind==3&&(counts.w&4)){
        float3 r=o+d*h.t+h.n*.004,s=reflect(d,h.n);
        color=shade(trace(r,s,true),r,s)*.76+float3(.018,.024,.028);
    }else color=shade(h,o,d);
    uint3 rgb=uint3(255*pineGrade(color)+.5);
    pixels[cell.xy]=(rgb.r<<16)|(rgb.g<<8)|rgb.b;
    if(counts.w&16){
        bool valid=h.surface>0 && h.t>0 && h.t<63.98 && (h.kind!=3 || !(counts.w&4));
        metadata[cell.xy]=valid?((uint(h.t*64+.5)<<4)|h.surface):0;
    }
}
