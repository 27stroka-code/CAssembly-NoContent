"""Embed the shared renderer and adapt its desktop path to GLSL 1.20."""
import json
import re
from pathlib import Path


def uniforms(match):
    return "".join(f"uniform {part.strip()};\n" for part in match[1].split(";") if part.strip())


def compatible(source):
    source = source.replace("#version 300 es", "#version 120")
    source = "\n".join(line.replace("highp ", "") for line in source.splitlines()
                       if not line.startswith("precision "))
    return re.sub(r"layout\(std140\) uniform \w+ \{([^}]+)\};", uniforms, source)


def scene_shader(source):
    source = source.replace("uniform Triangle tri[24];", "uniform vec4 triangles[120];")
    source = re.sub(r"layout\(location=\d\) out vec4 \w+;", "", source)
    source = re.sub(r"const vec3 (patchN|patchRGB)\[2\]=[^;]+;","",source)
    source = source.replace("patchN[j]", "(j==0?vec3(0,0,-1):vec3(-1,0,0))")
    source = source.replace("patchRGB[0]", "vec3(.72,.16,.055)").replace("patchRGB[1]", "vec3(.045,.52,.55)")
    source = source.replace(",uint candidates", "").replace(",avatar,mask", ",avatar").replace(",s,true,4095u", ",s,true")
    source = source.replace("    uint mask=4095u;","")
    source = re.sub(r"\(counts.w&(\d+)\)!=0",r"flag(\1.0)",source)
    source = source.replace("(counts.w&4)==0","!flag(4.0)").replace("(counts.w&10)==10","flag(2.0) && flag(8.0)")
    source = source.replace("bool originalRoom()", "bool flag(float bit){return mod(floor(float(counts.w)/bit),2.0)>0.5;}\nbool originalRoom()")
    for field,index in (("a",0),("e1",1),("e2",2),("n",3),("color",4)):
        for vertex in ("j", "face"):
            source = source.replace(f"tri[{vertex}].{field}", f"triangles[{vertex}*5+{index}]")
    source = source.replace("image=vec4", "gl_FragData[0]=vec4").replace("metadata=","gl_FragData[1]=")
    source = source.replace("vec2(packedDepth&255,packedDepth>>8)","vec2(mod(float(packedDepth),256.0),floor(float(packedDepth)/256.0))")
    source = source.replace("texelFetch(concrete,ivec2(uv*61.0)&127,0).r",
                            "(2.0*texture2D(concrete,(floor(uv*61.0)+.5)/128.0).r)")
    source = source.replace("textureLod(roomConcrete,uv,clamp(floor(log2(footprint*256.0)),0.0,9.0)).rgb","roomSample(uv,footprint)")
    index=source.index("vec3 shade(")
    return source[:index]+"""vec3 roomTexel(vec2 p,float size){
    vec2 cell=mod(p,size)+vec2(1024.0-2.0*size,0.0);
    return texture2D(roomConcrete,(cell+.5)/vec2(1024.0,512.0)).rgb;
}
vec3 roomSample(vec2 uv,float footprint){
    float size=512.0*exp2(-clamp(floor(log2(footprint*256.0)),0.0,9.0));
    vec2 p=uv*size-.5, f=fract(p), a=floor(p);
    return mix(mix(roomTexel(a,size),roomTexel(a+vec2(1,0),size),f.x),
               mix(roomTexel(a+vec2(0,1),size),roomTexel(a+1.0,size),f.x),f.y);
}
"""+source[index:]


def resolve_shader(source):
    source = source.replace("out vec4 image;", "").replace("image=vec4","gl_FragColor=vec4")
    source = source.replace("texture(", "texture2D(")
    source = source.replace("texelFetch(tex,cpuSource?p:ivec2(p.x,size.y-1-p.y),0).rgb",
        "texture2D(tex,(vec2(cpuSource?p:ivec2(p.x,size.y-1-p.y))+.5)/vec2(size)).rgb")
    source = source.replace("texelFetch(history,ivec2(h.x,int(sizes.w)-1-h.y),0).rgb",
        "texture2D(history,(vec2(h.x,int(sizes.w)-1-h.y)+.5)/sizes.zw).rgb")
    source = source.replace("(depthBytes.y<<8)","(depthBytes.y*256)")
    for name in ("sampleDepth","prev"):
        source = source.replace(name+">>4",f"floor(float({name})/16.0)")
        source = source.replace(name+"&15",f"int(mod(float({name}),16.0))")
    source = source.replace("clamp(ivec2(samplePos),ivec2(0),limit)","ivec2(clamp(samplePos,vec2(0),vec2(limit)))")
    source = source.replace("max(pos.x-1,0)","(pos.x>0?pos.x-1:0)").replace("min(pos.x+1,limit.x)","(pos.x<limit.x?pos.x+1:limit.x)")
    source = source.replace("b=min(a+1,limit)","b=ivec2(min(vec2(a)+1.0,vec2(limit)))")
    source = source.replace("min(ivec2(projected*sizes.zw/sizes.xy),ivec2(sizes.zw)-1)",
                            "ivec2(min(projected*sizes.zw/sizes.xy,sizes.zw-1.0))")
    return source


lines = []
for name, path, convert in (("scene", "web/gpu.frag", scene_shader),
                            ("resolve", "web/gpu_resolve.frag", resolve_shader)):
    web = Path(path).read_text(encoding="utf-8")
    modern = "\n".join(line.replace("highp ", "") for line in web.splitlines()
                       if not line.startswith("precision ")).replace("#version 300 es", "#version 330 core")
    for suffix, source in (("", convert(compatible(web))), ("_gl3", modern)):
        lines.append(f"static const char {name}_source{suffix}[] =")
        lines.extend(json.dumps(line+"\n") for line in source.splitlines())
        lines.append(";")
Path("build/gl_shaders.h").write_text("\n".join(lines)+"\n", encoding="ascii")
