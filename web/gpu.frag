#version 300 es
precision highp float;
precision highp int;
struct Triangle { vec4 a,e1,e2,n,color; };
layout(std140) uniform Frame {
    vec4 camera,forward,right,up,roomLo,roomHi,avatarLo,avatarHi,decor,view;
    ivec4 counts;
    vec4 boxLo[12],boxHi[12],boxColor[12],lampAt[4],lampColor[4],patchAt[2],bounce[2];
    Triangle tri[24];
};
uniform highp sampler2D roomConcrete;
uniform highp sampler2D concrete;
layout(location=0) out vec4 image;
#ifdef PRIMARY_TILES
uniform highp usampler2D primaryTiles;
#endif
#if !defined(PRIMARY_TILES) || defined(TEMPORAL_METADATA)
layout(location=1) out vec4 metadata;
#endif
const vec3 patchN[2]=vec3[2](vec3(0,0,-1),vec3(-1,0,0));
const vec3 patchRGB[2]=vec3[2](vec3(.72,.16,.055),vec3(.045,.52,.55));
struct Hit {float t; vec3 n,color; int kind,surface;};
Hit hit(float t,vec3 n,vec3 c,int k){return Hit(t,n,c,k,1);}
vec3 rayInverse(vec3 d){
    return (vec3(d.x<0.0?-1:1,d.y<0.0?-1:1,d.z<0.0?-1:1))/max(abs(d),1.e-7);
}
bool slab(vec3 o,vec3 inv,vec3 lo,vec3 hi,out float enter,out float leave){
    vec3 a=(lo-o)*inv,b=(hi-o)*inv;
    vec3 n=min(a,b), f=max(a,b);
    enter=max(max(n.x,n.y),n.z);leave=min(min(f.x,f.y),f.z);
    return enter<=leave;
}
vec3 normal(vec3 p,vec3 lo,vec3 hi){
    vec3 a=abs(p-lo),b=abs(p-hi);
    vec3 d=min(a,b);
    if(d.x<=d.y && d.x<=d.z)return vec3(a.x<=b.x?-1:1,0,0);
    if(d.y<=d.z)return vec3(0,a.y<=b.y?-1:1,0);
    return vec3(0,0,a.z<=b.z?-1:1);
}
bool originalRoom(){return (counts.w&32)!=0;}
vec3 fixtureHalf(int part){return part==0?vec3(.475,.07,.475):vec3(.39,.0125,.39);}
vec3 fixtureCenter(int part){return vec3(0,roomHi.y-(part==0?.07:.155),0);}
bool band(float x,float a,float b){return x>=a && x<=b;}
Hit roomSurface(float distance,vec3 p,vec3 n){
    if(originalRoom()){
        if(n.z>.5 && abs(p.x)<=decor.x && band(p.y,decor.y,decor.z)){
            bool glass=abs(p.x)<=decor.x-decor.w && band(p.y,decor.y+decor.w,decor.z-decor.w);
            return hit(distance,n,vec3(.023,.028,.036),glass?3:1);
        }
        return hit(distance,n,vec3(1,1,1),0);
    }
    p*=decor.xyz;
    if(n.z<0.0){
        if(band(p.x,-6.9,-4.4)&&band(p.y,.70,3.0))return hit(distance,n,patchRGB[0],2);
        if(band(p.x,2.0,5.65)&&band(p.y,.38,3.45))
            return hit(distance,n,vec3(.11,.13,.15),band(p.x,2.08,5.57)&&band(p.y,.46,3.37)?3:1);
    }
    if(n.x<0.0&&band(p.z,4.2,6.9)&&band(p.y,.7,3.0))return hit(distance,n,patchRGB[1],2);
    if(n.y<0.0&&band(p.x,-3.25,-1.55)&&band(p.z,2.1,2.7))return hit(distance,n,vec3(1,.79,.55),4);
    if(n.y<0.0&&band(p.x,3.3,4.7)&&band(p.z,-4.7,-4.42))return hit(distance,n,vec3(.58,.75,1),4);
    return hit(distance,n,n.y>0.0?vec3(.32,.33,.35):vec3(.45,.45,.43),0);
}
Hit trace(vec3 o,vec3 d,bool avatar,uint candidates){
    float e,t;
    vec3 inv=rayInverse(d);
    bool roomHit=slab(o,inv,roomLo.xyz,roomHi.xyz,e,t)&&t>0.0;
    bool roof=(counts.w&8)!=0;
    if(!roomHit&&roof)return hit(0.0,vec3(0,1,0),vec3(0),1);
    vec3 p=o+d*t;
    vec3 n=-normal(p,roomLo.xyz,roomHi.xyz);
    bool sky=!roomHit||(!roof&&n.y<0.0);
    float nearest=sky?1e20:t;
    int fixture=-1;
    if(originalRoom() && roof) for(int part=0;part<2;part++){
        vec3 halfExtent=fixtureHalf(part),center=fixtureCenter(part);
        float a,b;
        if(slab(o,inv,center-halfExtent,center+halfExtent,a,b)&&a>.001&&a<nearest){
            nearest=a;
            fixture=part;
        }
    }
    int box=-1,face=-1;
#ifdef PRIMARY_TILES
    for(int i=0;i<counts.x && candidates!=0u;++i,candidates>>=1u){
        if((candidates&1u)==0u)continue;
#else
    for(int i=0;i<counts.x;i++){
#endif
        float a,b;
        if(!slab(o,inv,boxLo[i].xyz,boxHi[i].xyz,a,b))continue;
        a=a>.001?a:b;
        if(a>=.001&&a<nearest){box=i;nearest=a;}
    }
    if(avatar && counts.z != 0 && slab(o,inv,avatarLo.xyz,avatarHi.xyz,e,t) && t>0.0 && e<nearest){
        for(int j=0;j<counts.z;j++){
            vec3 c=cross(d,tri[j].e2.xyz);
            float det=dot(tri[j].e1.xyz,c);
            if(abs(det)<1.e-7)continue;
            float invdet=1.0/det;
            vec3 s=o-tri[j].a.xyz;
            float u=dot(s,c)*invdet;
            if(u<0.0 || u>1.0)continue;
            vec3 q=cross(s,tri[j].e1.xyz);
            float v=dot(d,q)*invdet;
            if(v<0.0 || u+v>1.0)continue;
            float dist=dot(tri[j].e2.xyz,q)*invdet;
            if(dist>=.0001&&dist<nearest){face=j;nearest=dist;}
        }
    }
    if(face>=0){
        vec3 f=tri[face].n.xyz;
        Hit h=hit(nearest,dot(f,d)<0.0?f:-f,tri[face].color.xyz,1);h.surface=0;return h;
    }
    if(box>=0){
        Hit h=hit(nearest,normal(o+d*nearest,boxLo[box].xyz,boxHi[box].xyz),boxColor[box].xyz,1);
        h.surface=box+2;return h;
    }
    if(fixture>=0){
        vec3 halfExtent=fixtureHalf(fixture),center=fixtureCenter(fixture);
        Hit surface=hit(nearest,normal(o+d*nearest,center-halfExtent,center+halfExtent),
                        vec3(.012,.017,.025),fixture==0?1:6);
        surface.surface=0;
        return surface;
    }
    if(sky)return hit(0.0,vec3(0,1,0),vec3(0),5);
    return roomSurface(nearest,p,n);
}
bool blocked(vec3 p,vec3 q){
#ifdef PRIMARY_TILES
    // Test the same shortened light segment against the box without ray reciprocals.
    vec3 travel=q-p,midpoint=p+.498*travel,segment=.497*travel;
    vec3 extent=abs(segment);
    for(int i=0;i<counts.x;i++){
        vec3 halfSize=.5*(boxHi[i].xyz-boxLo[i].xyz);
        vec3 offset=midpoint-.5*(boxHi[i].xyz+boxLo[i].xyz);
        if(any(greaterThan(abs(offset),halfSize+extent)))continue;
        vec3 projected=halfSize.yzx*extent.zxy+halfSize.zxy*extent.yzx;
        if(all(lessThanEqual(abs(cross(offset,segment)),projected)))return true;
    }
#else
    if(counts.x==0)return false;
    vec3 inv=rayInverse(q-p);
    for(int i=0;i<counts.x;i++){
        float a,b;
        if(slab(p,inv,boxLo[i].xyz,boxHi[i].xyz,a,b)&&a<.995&&b>.001)return true;
    }
#endif
    return false;
}
vec3 shade(Hit h,vec3 p,vec3 d){
    if(h.kind==6)return vec3(.52,.70,.88);
    if(h.kind==5)return vec3(.23,.40,.61);
    if(h.kind==4)return h.color*(3.8*view.w);
    if(h.kind==3)return vec3(.055,.065,.079);
    vec3 biased=p+h.n*.004;
    vec3 light=(originalRoom()?vec3(.027,.032,.037):vec3(.072,.076,.084))*view.w;
    for(int i=0;i<counts.y;i++){
        vec3 delta=lampAt[i].xyz-p;
        float nd=dot(h.n,delta);
        if(nd>0.0&&!blocked(biased,lampAt[i].xyz)){
            float r2=dot(delta,delta);
            if(lampAt[i].w>0.0){
                float invDistance=inversesqrt(r2);
                if(originalRoom() && i==0){
                    float cone=smoothstep(roomLo.w,roomHi.w,delta.y*invDistance);
                    float ratio=r2*lampColor[i].w;
                    light+=vec3(.23,.257,.303)*lampColor[i].xyz*(lampAt[i].w*nd*invDistance*cone*max(0.0,1.0-ratio*ratio)/r2);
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
        light+=vec3(.026,.030,.036)*view.w*ceilingFill;
    }
    if((counts.w&2)!=0) for(int j=0;j<2;j++){
        vec3 delta=patchAt[j].xyz-p;
        float receive=dot(h.n,delta),emit=-dot(originalRoom()?vec3(0,1,0):patchN[j],delta);
        if(receive>0.0&&emit>0.0&&!blocked(biased,patchAt[j].xyz)){
            float r2=dot(delta,delta);
            light+=bounce[j].xyz*clamp((5.75/3.141593)*receive*emit/(r2*(r2+.85)),0.0,.65)*(1.0+1.3*ceilingFill);
        }
    }
    float tex=1.0;
    if(h.kind==0 && originalRoom()){
        float footprint=max(.004,h.t*view.z/max(.14,abs(dot(d,h.n))));
        float u=abs(h.n.x)>.5?roomHi.z-p.z:p.x-roomLo.x;
        float v=h.n.y>.5?p.z-roomLo.z:h.n.y<-.5?roomHi.z-p.z:roomHi.y-p.y;
        vec2 uv=vec2(u,v)*.5;
        return light*textureLod(roomConcrete,uv,clamp(floor(log2(footprint*256.0)),0.0,9.0)).rgb;
    }
    if(h.kind==0){
        float footprint=max(.004,h.t*view.z*.5/max(.14,abs(dot(d,h.n))));
        vec2 uv=vec2(abs(h.n.x)>.5?p.z:p.x,abs(h.n.y)>.5?p.z:p.y)+16.0;
        vec2 tile=uv*.5;
        vec2 seam=tile-vec2(ivec2(tile)), dist=min(seam,1.0-seam);
        float groove=clamp((.009+footprint*.5-min(dist.x,dist.y))/footprint,0.0,1.0);
        float sampleValue=texelFetch(concrete,ivec2(uv*61.0)&127,0).r;
        tex=mix(sampleValue,1.0,clamp(footprint*5.0,0.0,.7))*(1.0-.21*groove*clamp(.02/footprint,0.0,1.0));
    }
    return light*h.color*tex;
}
vec3 pineGrade(vec3 radiance){
    vec3 exposed=max(radiance,0.0)*.95;
    vec3 shoulder=exposed*inversesqrt(1.0+exposed*exposed);
    vec3 rgb=pow(shoulder,(1.10+.20*sqrt(shoulder))/2.2);
    float low=min(rgb.r,min(rgb.g,rgb.b));
    float high=max(rgb.r,max(rgb.g,rgb.b));
    float mid=(low+high)*.5;
    float response=(1.0-(high-low))*(1.0-high)*(rgb.r+rgb.g+rgb.b)*(5.0/3.0);
    float chroma=(1.0+.85*response)*(1.0-.06375*(1.0-mid));
    return clamp(mid+(rgb-mid)*chroma,0.0,1.0);
}

vec3 cameraRay(){
    vec2 cell=vec2(gl_FragCoord.x,view.y-gl_FragCoord.y);
    return forward.xyz+up.xyz*((view.y*.5-cell.y-forward.w)*view.z)+
           right.xyz*((cell.x+camera.w-view.x*.5)*view.z);
}
void main(){
    vec3 o=camera.xyz;
    vec3 d=cameraRay();
    uint mask=4095u;
    bool avatar=(counts.w&1)!=0;
#ifdef PRIMARY_TILES
    ivec2 pixel=ivec2(gl_FragCoord.x,view.y-gl_FragCoord.y);
    uint tile=texelFetch(primaryTiles,pixel/32,0).r;
    mask=tile&4095u;
    avatar=(tile&4096u)!=0u;
#endif
    Hit h=trace(o,d,avatar,mask);
    vec3 p=o+d*h.t;
    vec3 color;
    if(h.kind==3&&(counts.w&4)!=0){
        vec3 r=p+h.n*.004,s=reflect(d,h.n);
        Hit reflected=trace(r,s,true,4095u);
        color=shade(reflected,r+s*reflected.t,s)*.76+vec3(.018,.024,.028);
    }else color=shade(h,p,d);
    vec3 rgb=floor(255.0*pineGrade(color)+.5);
    image=vec4(rgb/255.0,1.0);
#if !defined(PRIMARY_TILES) || defined(TEMPORAL_METADATA)
    if((counts.w&16)!=0){
        bool valid=h.surface>0 && h.t>0.0 && h.t<63.98 && (h.kind!=3 || (counts.w&4)==0);
        int packedDepth=valid?(int(h.t*64.0+.5)*16+h.surface):0;
        metadata=vec4(vec2(packedDepth&255,packedDepth>>8)/255.0,0,1);
    }else metadata=vec4(0);
#endif
}

