// Portable v2 SDR operations. caneA is the current full-size encoded input.
// The host applies the project mix once, after all colour operations.
// 32 by 32 toroidal blue-noise ranks. Byte order runs left to right.
// Generated with blue-noise.cjs. No external texture or sampler is required.
const uint caneBlueTable[256] = uint[256](
    0x44b41d81u,0x0663ba98u,0x729e16d7u,0x0ffc60c6u,0x29bb69deu,0xd82ff463u,0x8d317f9fu,0xd9996d17u,
    0x6cde93acu,0x49ea7f0eu,0x41ee5aafu,0x734aaad9u,0x84993fb0u,0x3f8ec315u,0xcff21bb5u,0x5c3bc0a4u,
    0xc91530e9u,0x951f39fdu,0x8bbd2780u,0xd0812e0cu,0xcdf95f19u,0x0472ad52u,0x567445e6u,0x11f17d29u,
    0x88527a68u,0xb6d55ba4u,0x4f1a6df3u,0x27be97f6u,0x3a0d7eebu,0x5ff821ddu,0xa90ec598u,0xcf4e04e0u,
    0x3decb739u,0x4c7501c1u,0xd19bdc32u,0x44e05970u,0x9fb9538fu,0xd235856au,0x34fe8650u,0xa08cb663u,
    0x229b07c6u,0x12a7e46au,0xaa0562c7u,0x03b11e3au,0xf132d5a5u,0x12a5c108u,0x926a22b2u,0x1bf544cdu,
    0xd755fb80u,0x7ef83794u,0x83fe4292u,0x7b64efc4u,0x617820fcu,0x72ee4895u,0xebc141dbu,0x59712e14u,
    0x4775ab27u,0x2858b815u,0x542bbddeu,0xcc2d8e0du,0x17c34258u,0x315b26deu,0x7858078fu,0xd2e4b2a1u,
    0xe8c00c96u,0x6e0ace87u,0x759d19adu,0x15dba3e7u,0x8aec9ab8u,0xbe7fd1aeu,0x25e1a7f9u,0x378b014bu,
    0x233d68ebu,0x4be6a15eu,0xd05ef08au,0x3e6c4e33u,0x38690985u,0x169f034du,0xb9854662u,0x51c265f6u,
    0xf49bd5afu,0x307c3ab3u,0xb14204d6u,0xf87dc01du,0xc727e4a9u,0x3ee571feu,0x36cd1fd7u,0x117ed795u,
    0x0381572bu,0x97fb1c6fu,0xfa8467b5u,0x2c01dd93u,0xa57c51cbu,0xb5932f5au,0x0e77a36eu,0xff451c5cu,
    0x4bcb1391u,0x0e5cc4dcu,0x16a729cau,0x56a6603cu,0x0bd81b89u,0xf51a86bfu,0xb0ea4e09u,0x6eb89df2u,
    0x31efa8c2u,0x7647a28bu,0x70e74ddfu,0xbdf07acdu,0x66f33b99u,0x57cadf45u,0x4124da82u,0x38da2d86u,
    0x627322e7u,0x23ea17bbu,0xb9355f90u,0x13294a0au,0x20aa6fd2u,0xac6c2a9eu,0x6bc59432u,0x5f7c04ceu,
    0x0ba0438au,0xa98237f8u,0xf49d06bfu,0x83e6b088u,0xbbe3074fu,0x4702fa8eu,0x540bb4edu,0x184de3a2u,
    0x53dfc8abu,0x3e5dcc91u,0x1c7bd1feu,0xa03764dbu,0x3d7b5ef7u,0x88c57454u,0xf37e611au,0xf9be8e22u,
    0x781d3565u,0x75e101b4u,0x2f466613u,0x1dcc9654u,0x11c830b4u,0x9ce823d5u,0x47d138bfu,0x087233aeu,
    0xd49aef85u,0x2d9e4926u,0xa3ed8db3u,0x497910c3u,0xeb9b8bddu,0x4f3464a9u,0x109afb77u,0x40d85de9u,
    0x6c550fb1u,0xe9c887f6u,0x80bc2056u,0x61fd28e0u,0x43246b05u,0xe1b50b82u,0x896b2507u,0xcb9d1abcu,
    0x14c1e22du,0x0d6432abu,0x023cd496u,0xd090b05cu,0x55bbf0a7u,0x68d492fdu,0xdf53c4a6u,0x4afc7c3fu,
    0x40907762u,0x77bf52dau,0xf37a4ff9u,0x1334466eu,0x7317407du,0x4a182acau,0xac2cec8cu,0x941f6900u,
    0xa21ef20au,0x2be2067du,0x2fb61ba8u,0xbaeac99cu,0xa5d3e458u,0xf57bb23cu,0xd679123bu,0xafc7e89cu,
    0x68c935d6u,0x408fb8ffu,0xe68dce6bu,0x6f23820au,0x02872b97u,0xa157e769u,0x44b665cfu,0x834c2660u,
    0x46b35b9cu,0x9e195b24u,0x485d10edu,0xf752a6d8u,0xf550b10fu,0x08be2198u,0x0dff962eu,0x3cf7ba91u,
    0x9408ed21u,0x4ccc74e5u,0xb32683bau,0x3ac01870u,0x3065dcc9u,0xda8948c6u,0x36c74e73u,0x6d0579e0u,
    0xd27187dcu,0x00f6ad2eu,0x98fdd967u,0x8f5eef38u,0x81a32576u,0xad6016e3u,0xae8414e9u,0xa8c55a21u,
    0x1455b731u,0x2a803d9au,0x09593493u,0x05ab7fc3u,0x410cff49u,0x3ffa70b2u,0xd466a425u,0x508df145u,
    0xe142fb10u,0xe257bc67u,0xd379aecau,0xd0e81e43u,0x5dd3b799u,0x9706cb95u,0x11f753cfu,0xd3199f74u,
    0xc68ca17au,0xa20cee1fu,0xf2124b20u,0x5a336da4u,0xee2c7118u,0xb756361cu,0xbd913978u,0x673ee32au,
    0x760236ecu,0x6f894da8u,0x88b966fau,0x84bcdd51u,0xac8c50f1u,0xf08ad676u,0xaa00e51eu,0xafc28659u,
    0xf461ce51u,0xc433d928u,0x2ce23b90u,0xa0249203u,0xe500c839u,0x6a0fa648u,0xdb63c24cu,0x2809fc43u
);
float caneBlue(uvec2 coord) {
    uint i=(coord.y&31u)*32u+(coord.x&31u);
    uint v=(caneBlueTable[int(i>>2u)]>>((i&3u)*8u))&255u;
    return (float(v)+.5)/256.-.5;
}
float caneColourY(vec3 c) { return dot(c,vec3(.2126,.7152,.0722)); }
float canePeak(vec3 c) { return max(max(c.x,c.y),c.z); }
vec3 caneColourAt(vec2 uv) { return texture(caneA,clamp(uv,pixel*.5,1.-pixel*.5)).rgb; }

// Narrow detail and wider contrast in encoded space. Compression contours
// and ink outlines are excluded from smoothing. Bound the amplified result
// by the observed neighbours instead of creating new light or dark fringes.
vec3 caneDetail(vec2 uv,vec3 c,float localAmount,float sharp,float deband) {
    if(localAmount==0. && sharp==0. && deband==0.) return c;
    float y=caneColourY(c),nearMean=0.,wideMean=0.,lo=y,hi=y;
    vec3 smoothColour=c;
    float weight=1.;
    for(int i=0;i<4;i++) {
        vec2 d=(i<2?vec2(1.,0.):vec2(0.,1.))*(i%2==0?1.:-1.)*pixel;
        vec3 n=caneColourAt(uv+d);
        float yn=caneColourY(n);
        nearMean+=yn*.25;
        lo=min(lo,yn);hi=max(hi,yn);
        if(localAmount!=0.) wideMean+=.25*caneColourY(caneColourAt(uv+d*3.5));
        if(deband>0.) {
            float w=1.-smoothstep(.007,.045,canePeak(abs(c-n)));
            smoothColour+=w*n;weight+=w;
        }
    }
    vec3 clean=mix(c,smoothColour/weight,deband);
    float edge=1.-smoothstep(.10,.36,hi-lo);
    float detail=(y-nearMean)*sharp+(y-wideMean)*localAmount*.48;
    detail=clamp(detail*edge,lo-y,hi-y);
    return clamp(clean+vec3(detail),0.,1.);
}

// Original display approximations. The two inspired curves do not implement
// a colour-management standard, camera transform or HDR output transform.
vec3 caneTone(vec3 c,int curve) {
    if(curve==0) return c;
    float y=max(caneColourY(c),.000001);
    if(curve==1) return c/(1.+y); // Luminance Reinhard
    if(curve==2) {
        float mapped=y*(y+.12)/(y*(y+.50)+.04);
        return c*(mapped/y);
    }
    if(curve==3) {
        // ACES-inspired channel shoulders with highlights trending to neutral.
        vec3 x=mix(c,vec3(y),.09);
        vec3 mapped=x*(1.9*x+.18)/(x*(1.95*x+.45)+.11);
        return mix(mapped,vec3(caneColourY(mapped)),.13*smoothstep(.45,2.,y));
    }
    // AgX-inspired log exposure and smooth sigmoid with a soft chroma taper.
    float stops=log2(y/.18);
    float u=clamp((stops+9.)/14.5,0.,1.);
    float mapped=pow(u*u*(3.-2.*u),4.3);
    return mix(c*(mapped/y),vec3(mapped),.57*smoothstep(.46,1.,mapped));
}
vec3 caneLimitGamut(vec3 c,float strength) {
    if(strength==0.) return c;
    float y=clamp(caneColourY(c),0.,1.);
    vec3 delta=c-vec3(y);
    float t=min((1.-y)/max(.000001,canePeak(delta)),y/max(.000001,canePeak(-delta)));
    return mix(c,vec3(y)+delta*clamp(t,0.,1.),strength);
}
// A 9³ sRGB cube is stored in nine adjacent slices of a sampled image.
// Index arithmetic is identical in WebGL, core GL and Vulkan. No filtering
// outside a slice and no file or resource identifier is exposed to a guest.
vec3 caneCubeRGB(ivec3 cell) {
    return texelFetch(caneB,ivec2(cell.x+cell.z*9,cell.y),0).rgb;
}
vec3 caneCube9(vec3 encoded) {
    vec3 at=clamp(encoded,0.,1.)*8.;
    ivec3 cell=min(ivec3(floor(at)),ivec3(7));
    vec3 f=at-vec3(cell);
    vec3 lo=mix(mix(caneCubeRGB(cell),caneCubeRGB(cell+ivec3(1,0,0)),f.x),
                mix(caneCubeRGB(cell+ivec3(0,1,0)),caneCubeRGB(cell+ivec3(1,1,0)),f.x),f.y);
    vec3 hi=mix(mix(caneCubeRGB(cell+ivec3(0,0,1)),caneCubeRGB(cell+ivec3(1,0,1)),f.x),
                mix(caneCubeRGB(cell+ivec3(0,1,1)),caneCubeRGB(cell+ivec3(1,1,1)),f.x),f.y);
    return mix(lo,hi,f.z);
}
vec3 caneGrade(vec2 uv,vec3 current) {
    vec4 white=canePassData[30],levels=canePassData[31],tone=canePassData[32];
    vec4 split=canePassData[33],detail=canePassData[34];
    if(all(equal(white,vec4(0.))) && all(equal(levels,vec4(1.,1.,0.,0.))) &&
       all(equal(tone,vec4(1.,1.,0.,0.))) && all(equal(split,vec4(0.))) &&
       all(equal(detail,vec4(0.)))) return current;
    vec3 c=caneDecode(caneDetail(uv,current,split.z,split.w,detail.x));
    vec3 balance=exp2(vec3(.30*white.y+.12*white.z,-.12*white.z,-.32*white.y+.12*white.z));
    c*=balance*(exp2(white.x)/caneColourY(balance));
    c=max(vec3(0.),c+white.w*clamp(1.-c,0.,1.))*levels.y;
    if(levels.x!=1.) c=pow(c,vec3(1./max(.5,levels.x)));
    float y=caneColourY(c);
    // Keep absolute black fixed. The soft recovery is strongest above black.
    c*=1.+levels.z*.75*smoothstep(.001,.02,y)*(1.-smoothstep(.02,.35,y));
    if(tone.x!=1.) c*=pow(max(caneColourY(c),.0001)/.18,tone.x-1.);
    y=caneColourY(c);
    float warmth=mix(split.x,split.y,smoothstep(.055,.64,y));
    c*=vec3(1.)+warmth*vec3(.18,-.033,-.20);
    c=caneTone(c,int(tone.w+.5));
    float peak=canePeak(c);
    if(peak>.70 && levels.w>0.) {
        float d=peak-.70;
        float compressed=.70+d/(1.+d/.30);
        c*=mix(1.,compressed/peak,levels.w);
    }
    y=caneColourY(c);
    float chroma=(canePeak(c)+canePeak(-c))/max(.05,canePeak(c));
    float saturation=tone.y*(1.+tone.z*pow(1.-clamp(chroma,0.,1.),2.));
    c=vec3(y)+(c-vec3(y))*saturation;
    c=caneEncode(clamp(caneLimitGamut(c,detail.z),0.,1.));
    if(detail.w>0.) c=mix(c,caneCube9(c),detail.w);
    if(detail.y>0.) c+=vec3(caneBlue(uvec2(floor(uv/pixel)))*detail.y/255.);
    return clamp(c,0.,1.);
}

// Luminance soft knee in linear light. The ghost and streak terms are
// screen-space approximations and do not imply an identified light source.
vec3 caneLensLight(vec2 uv,float threshold) {
    vec3 c=caneDecode(caneColourAt(uv));
    float y=caneColourY(c);
    float d=y-threshold,q=clamp((d+.075)/.15,0.,1.);
    return c*(max(d,.075*q*q)/max(.0001,y));
}
float caneGrain(uvec2 coord,uint frame) {
    uint h=coord.x*2654435761u+coord.y*1597334677u+frame*2246822519u+127u;
    h=(h^(h>>13u))*3266489917u;
    h=h^(h>>16u);
    return float(h&65535u)/65535.-.5;
}
vec3 caneLens(vec2 uv,vec3 current) {
    vec4 optics=canePassData[35],effects=canePassData[36],tuning=canePassData[37];
    if(all(equal(optics,vec4(0.))) && all(equal(effects,vec4(0.)))) return current;
    // Distance in source pixels keeps circles round on non-square images.
    vec2 p=(uv-.5)/pixel,corner=vec2(.5)/pixel;
    float radial=clamp(dot(p,p)/dot(corner,corner),0.,1.);
    vec2 st=.5+(uv-.5)*(1.+optics.x*radial)/(1.+max(0.,optics.x));
    vec3 colour=optics.x!=0.?caneColourAt(st):current;
    if(optics.y>0.) {
        vec2 shift=p/max(length(p),1.)*pixel*(radial*optics.y);
        colour.r=caneColourAt(st+shift).r;
        colour.b=caneColourAt(st-shift).b;
    }
    vec3 c=caneDecode(colour),spread=vec3(0.);
    float radius=tuning.y,threshold=tuning.z;
    if(effects.x>0. || effects.y>0.) {
        vec3 halo=vec3(0.);
        for(int i=0;i<4;i++) {
            vec2 axis=i<2?vec2(1.,0.):vec2(0.,1.);
            vec2 d=axis*(i%2==0?1.:-1.);
            vec2 diagonal=vec2(d.x+d.y,d.y-d.x);
            halo+=.15*caneLensLight(st+d*pixel*(radius*.47),threshold);
            halo+=.10*caneLensLight(st+diagonal*pixel*(radius*.7071),threshold);
        }
        spread+=effects.y*halo*.68;
        spread+=effects.x*vec3(.82,.19,.055)*caneColourY(halo);
    }
    if(effects.z>0.) {
        vec3 streak=vec3(0.);
        for(int i=1;i<=6;i++) {
            float k=float(i);
            vec2 d=vec2(k*k*(radius/4.)*pixel.x,0.);
            streak+=(7.-k)*(caneLensLight(st-d,threshold)+caneLensLight(st+d,threshold));
        }
        spread+=effects.z*vec3(.74,.87,1.)*streak/42.;
    }
    if(effects.w>0.) {
        vec2 ghost=.5-(st-.5)*.84;
        vec2 d=pixel*1.5;
        vec3 reflection=caneLensLight(ghost+d,threshold)+caneLensLight(ghost-d,threshold);
        d.x=-d.x;
        reflection+=caneLensLight(ghost+d,threshold)+caneLensLight(ghost-d,threshold);
        spread+=effects.w*vec3(.046,.070,.080)*reflection*(1.-smoothstep(.7,1.,radial));
    }
    c+=spread*(1.-c);
    c*=1.-.83*optics.z*smoothstep(.04,1.,radial);
    c=caneEncode(clamp(c,0.,1.));
    if(optics.w>0.) {
        uint phase=uint(mod(floor(max(time,0.)*tuning.x),65536.));
        float n=caneGrain(uvec2(floor(uv/pixel)),phase);
        float y=caneColourY(c);
        c+=vec3(n*optics.w*.085*(4.*y*(1.-y)));
    }
    return clamp(c,0.,1.);
}
