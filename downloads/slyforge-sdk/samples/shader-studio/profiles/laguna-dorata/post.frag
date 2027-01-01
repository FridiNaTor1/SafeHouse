// SlyForge Look: Laguna Dorata
// SafeHouse: water-surfaces 1
// SafeHouse: sky-controls 1
// SlyForge: scene-weather 1
// SafeHouse: surface-lightning 1
// One scene pass. Time is simulation time, never the system clock.
// Read native sky colour and precipitation by default. Cycle is a visual override.
const bool cycleEnabled = true;
const float cycleSeconds = 600.0;
const float phase = 0.483;
// Follow the native precipitation. Dry scenes and snow make no splashes.
const float rainStrength = .60;
const float strikeStrength = .88;
const float waterDensity = 0.70;
const float reflectionGain = 1.65;
const float rayStrength = 0.45;
const float bloomStrength = 0.39;
const float focusStrength = 0.23;
float lum(vec3 c){return dot(c,vec3(.2126,.7152,.0722));}
float hash2(vec2 v){
    vec3 n=fract(v.xyx*vec3(.1031,.1030,.0973));
    n+=dot(n,n.yzx+33.33);
    return fract((n.x+n.y)*n.z);
}
float field(vec2 p){
    vec2 g=floor(p),a=fract(p);
    a=a*a*(3.-2.*a);
    return mix(mix(hash2(g),hash2(g+vec2(1,0)),a.x),
               mix(hash2(g+vec2(0,1)),hash2(g+1.),a.x),a.y);
}
float vapor(vec3 p){
    float z=floor(p.z);
    float u=fract(p.z);
    return mix(field(p.xy+z*vec2(4.1,13.7)),field(p.xy+(z+1.)*vec2(4.1,13.7)),u*u*(3.-2.*u));
}
// Integrate a finite altitude interval front to back. Height, wind and
// optical depth vary inside the layer as well as over the horizon.
vec3 cloudBank(vec3 sky,vec3 ray,vec3 light,float day,float gold,float tick){
    vec3 lightColor=mix(vec3(.39,.55,.83),vec3(1.,.96,.89),day)+gold*vec3(.29,-.16,-.37);
    vec3 scatter=vec3(0.);
    float trans=1.;
    float mu=max(0.,dot(ray,light));
    vec3 f=ray/max(.14,ray.z+.09);
    for(int i=0;i<5;++i){
        float h=(float(i)+.5)*.2;
        vec3 p=vec3(f.xy*(1.9+.84*h)+camera.xy*.00008+tick*vec2(.014,.004),h*1.35);
        float n=.74*vapor(p)+.26*field(p.xy*2.7+4.4+h*.9);
        float d=smoothstep(.35,.68,n-.60*(h-.52)*(h-.52));
        float a=1.-exp(-d*.65);
        float rim=(.4+.6*h)*(.36+.64*day)+.7*pow(mu,18.)*(1.-d);
        scatter+=trans*a*(lightColor*rim+vec3(.048,.072,.118)+gold*vec3(.09,-.02,-.04));
        trans*=1.-a;
    }
    return mix(sky,sky*trans+scatter,smoothstep(.0,.18,ray.z));
}
float drops(vec2 p,float tick,float rate,float visibleRange){
    p.x-=p.y*.115;
    p.y+=tick*rate;
    vec2 tile=floor(p);
    float s=hash2(tile);
    vec2 loc=fract(p)-vec2(.1+.8*fract(s*97.),.5);
    float thin=1.-smoothstep(.012,.065,abs(loc.x));
    float taper=1.-smoothstep(.02,.30,abs(loc.y));
    // Reject streaks behind the nearest opaque surface.
    float z=115.+fract(s*47.)*(rate>15.?930.:375.);
    return thin*taper*smoothstep(.66,.93,s)*smoothstep(z,z+40.,visibleRange);
}
// World-space impact cells. Splash crowns expand and collapse independently.
// The derivative footprint suppresses shimmering subpixel ripples at distance.
float impact(vec3 p,vec3 n,vec3 view,float tick,float footprint){
    // Project the last part of the falling drop and its splash against the
    // receiving tangent plane. The tip reaches the impact centre at age zero.
    vec2 grid=p.xy/27.;
    vec2 cell=floor(grid);
    float seed=hash2(cell);
    vec2 centre=.29+.42*fract(vec2(seed*32.1,seed*71.8));
    vec2 offset=fract(grid)-centre;
    float rate=1.15+.9*seed;
    float age=fract(tick*rate+seed*15.);
    float d=length(offset);
    float band=max(.016,.022*footprint);
    float circle=1.-smoothstep(.0,band,abs(d-(.015+.37*age)));
    float tip=(1.-smoothstep(.0,.075,d))*(1.-smoothstep(.01,.13,age));
    float spray=(tip+.48*circle)*(1.-smoothstep(.0,.35,age));
    // A pair of secondary beads follows a short ballistic arc (centimetres).
    // Project the normal displacement back onto this face along the view ray.
    float t=age/rate;
    if(t<.12){
        vec2 axis=fract(vec2(seed*19.,seed*13.))-.5;
        axis*=inversesqrt(max(.001,dot(axis,axis)));
        float height=t*(59.-490.*t);
        vec2 flight=(n-view/min(-.08,dot(n,view))).xy*height;
        vec2 spread=axis*(39.*t);
        vec2 q=offset*27.-flight;
        float bead=min(length(q-spread),length(q+spread*.78));
        spray+=.75*(1.-smoothstep(.0,max(.52,footprint*.72),bead))*
               (1.-smoothstep(.08,.12,t))*(1.-smoothstep(2.,4.,length(flight)));
    }
    float h=max(1.-age,0.)*4.6;
    if(h<.24){
        vec3 up=vec3(-.12,.03,1.);
        vec3 slide=up-view*dot(n,up)/min(-.08,dot(n,view));
        vec2 end=slide.xy*h;
        vec2 a=slide.xy*.065;
        float along=clamp(dot(offset-end,a)/max(dot(a,a),.00001),0.,1.);
        float miss=length(offset-end-a*along);
        spray+=.52*(1.-smoothstep(.0,band,miss))*(1.-smoothstep(.04,.24,length(end)));
    }
    return spray*(1.-smoothstep(1.3,4.,footprint));
}
vec4 probe(vec2 uv) {
    vec3 col=sfSample(uv);
    float valid=(1.-smoothstep(.000001,.000015,sfDepth(uv)))*smoothstep(.022,.115,lum(col));
    return vec4(col,1.)*valid;
}
vec3 sfShade(vec3 rgb,vec2 uv){
    const float tau=6.283185307;
    float tick=time;
    float arc=tau*(phase+mod(tick,cycleSeconds)/cycleSeconds);
    float alt=sin(arc);
    float day=smoothstep(-.26,.36,alt);
    float gold=1.-smoothstep(.01,.39,abs(alt));
    vec2 weather=sfSceneWeather();
    float rain=rainStrength*max(0.,weather.x);
    float snow=max(0.,-weather.x);
    vec4 skySamples=probe(vec2(.25,.91))+probe(vec2(.5,.93))+probe(vec2(.75,.91));
    float exposure=smoothstep(.04,1.9,skySamples.a);
    float strike=clamp(weather.y,0.,1.)*strikeStrength;
    vec3 sourceSky=skySamples.rgb/max(.001,skySamples.a);
    if(!cycleEnabled){
        day=mix(.55,smoothstep(.18,.68,lum(sourceSky)),exposure);
        gold=exposure*smoothstep(.05,.4,sourceSky.r-sourceSky.b);
        alt=mix(.4,.1,gold);
    }
    vec3 sun=normalize(vec3(.043,cycleEnabled?cos(arc):-1.,abs(alt)*.83+.055));
    vec4 farH=clipToWorld*vec4(uv*2.-1.,0.,1.);
    vec3 ray=normalize(farH.xyz-camera.xyz*farH.w);
    float depth=sfDepth(uv);
    // Reconstruct from the depth already fetched for sky masking.
    vec4 point=clipToWorld*vec4(uv*2.-1.,max(depth,1e-8),1.);
    vec3 pos=point.xyz/max(point.w,1e-12);
    float dist=length(pos-camera.xyz);
    vec3 axSun=dFdx(pos),aySun=dFdy(pos);
    vec3 source=normalize(vec3(-.84,.49,.59));
    vec3 bolt=vec3(.60,.78,1.);
    vec3 waterPoint;
    bool stream;
    float water=sfWaterPoint(uv,waterPoint,stream);
    float y=lum(rgb);
    int flags=surface.w<-.5?int(.5-surface.w)-1:3;
    float sky=(1.-smoothstep(.000001,.000015,depth))*(1.-water)*smoothstep(.018,.085,y);
    float mu=max(0.,dot(ray,sun));
    vec3 light=mix(vec3(.41,.59,1.),vec3(1.,.97,.83),day);
    light=mix(light,vec3(1.,.55,.22),gold*.85);
    vec2 screen=(uv-.5)*vec2(pixel.y/pixel.x,1.);
    // Leave the near field and the player framing corridor in focus.
    float radius=smoothstep(1650.,3700.,dist)*smoothstep(.16,.42,length(screen*vec2(1.05,.72)));
    float blur=focusStrength*radius*(1.-sky)*(1.-water);
    vec2 o=vec2(pixel.y>0.?pixel.x/pixel.y:1.,1.)*.0025;
    vec2 a=o*vec2(1.3,.46),b=o*vec2(-.46,1.3);
    vec3 c0=sfSample(uv+a),c1=sfSample(uv-a),c2=sfSample(uv+b),c3=sfSample(uv-b);
    vec3 c=mix(rgb,(c0+c1+c2+c3)*.25,blur);
    vec3 bloom=max(c0-.68,0.)+max(c1-.68,0.)+max(c2-.68,0.)+max(c3-.68,0.);
    vec3 tint=mix(vec3(.77,.89,1.09),vec3(1.12,1.09,1.),day)+gold*vec3(.12,.025,-.03);
    c*=tint;
    // Warm low-angle light on surfaces facing the sun, with cool recesses.
    vec3 nSun=cross(axSun,aySun);
    nSun*=inversesqrt(max(dot(nSun,nSun),1.e-12));
    if(dot(nSun,ray)>0.)nSun=-nSun;
    float rim=max(0.,dot(nSun,sun));
    float warm=gold*(1.-sky)*(1.-water)*smoothstep(.015,.16,y);
    c+=warm*(vec3(.95,.40,.09)*(.08+.60*c)*(.32+.8*rim));
    c+=gold*vec3(.12,.046,.006)*pow(mu,16.)*(1.-sky)*smoothstep(600.,3800.,dist);
    if(!cycleEnabled)c=mix(rgb,c,.37+.63*exposure);
    float haze=smoothstep(530.,4800.,dist)*(.04+.11*(cycleEnabled?1.:exposure));
    c=mix(c,mix(vec3(.10,.19,.32),vec3(.47,.59,.65),day)+gold*vec3(.34,.06,-.12),haze*smoothstep(.01,.12,y));
    if((cycleEnabled || exposure>0.) && sky>.001 && ray.z>-.06 && (flags&1)!=0){
        float horizon=1.-smoothstep(-.02,.52,ray.z);
        vec3 zenith=mix(vec3(.024,.052,.15),vec3(.13,.41,.69),day);
        vec3 edge=mix(vec3(.14,.20,.33),vec3(.76,.87,.94),day);
        zenith=mix(zenith,vec3(.49,.16,.17),gold);
        vec3 skyCol=mix(zenith,mix(edge,vec3(1.,.52,.23),gold),horizon);
        if(!cycleEnabled)skyCol=mix(rgb,skyCol,.31*exposure);
        if(cycleEnabled && (flags&2)!=0)skyCol+=light*(.67*smoothstep(.9995,.9998,mu)+.27*pow(mu,88.));
        if(ray.z>0.)skyCol=cloudBank(skyCol,ray,sun,day,gold,tick);
        c=mix(c,skyCol,sky*(cycleEnabled?.89:.39*exposure));
    }
    if(water>.01 && !stream && camera.z>waterPoint.z){
        vec2 p=waterPoint.xy*.007;
        float n=field(p*vec2(.84,3.8)+vec2(.35,-.84)*tick);
        float wave=field(p*vec2(1.7,7.)+vec2(-.28,1.31)*tick+n);
        // Absorption obscures the bed. The sky and reflected scene stay above it.
        float deep=smoothstep(8.,190.,dist-length(camera.xyz-waterPoint));
        float oblique=1.-smoothstep(.0,.83,-ray.z);
        vec3 body=mix(vec3(.018,.085,.15),vec3(.035,.31,.36),day);
        body+=vec3(.01,.048,.052)*(n+wave-.9);
        float density=waterDensity*clamp(.37+.64*deep+.26*oblique,.0,1.);
        vec3 pool=mix(c,body,density);
        float rangeM=length(camera.xyz-waterPoint)*.01;
        float ocean=smoothstep(32.,96.,rangeM);
        // Screen-space hits become unstable near the horizon. Replace only distant
        // water by a broad swell and a filtered reflection of the current skyline.
        vec3 rippled=pool;
        if(rangeM<96.)rippled=mix(pool,sfCanalWater(pool,uv),1.-smoothstep(75.,96.,rangeM));
        float glint=.58*n+.42*wave;
        float grazing=1.-smoothstep(.0,.57,-ray.z);
        vec3 incoming=reflect(ray,vec3(0,0,1));
        float flash=pow(max(0.,dot(incoming,sun)),28.);
        vec3 lake=mix(pool,rippled,reflectionGain);
        lake*=vec3(.93,1.,.96);
        float track=pow(max(0.,dot(normalize(incoming.xy+vec2(.0001)),normalize(sun.xy))),48.);
        float broken=smoothstep(.21,.82,glint);
        vec3 skyRefl=mix(vec3(.21,.38,.55),vec3(.80,.86,.92),day);
        skyRefl=mix(skyRefl,vec3(1.,.57,.27),gold);
        lake=mix(lake,skyRefl,(cycleEnabled?1.:exposure)*(.34+track*.47)*(.17+.83*grazing)*(.42+.58*broken));
        lake+=light*(.045+.37*flash)*smoothstep(.53,.82,glint);
        // Brief, expanding rain rings in world space with a distance fade.
        if(rain>0.){
            vec2 cell=p*2.;
            float seed=hash2(floor(cell));
            float age=fract(tick*1.6+seed*4.);
            float ring=abs(length(fract(cell)-.5)-age*.43);
            lake+=rain*(1.-smoothstep(.0,.042,ring))*(1.-age)*.23*(1.-grazing);
        }
        if(ocean>0.){
            vec2 stretch=vec2(dot(p,vec2(.24,.97)),dot(p,vec2(-.97,.24)));
            float tide=field(p*.13+vec2(.09,.048)*tick);
            float slope=field(vec2(stretch.x*.23,stretch.y*.86)+tide+vec2(-.04,.32)*tick);
            float detail=1.-smoothstep(66.,200.,rangeM);
            float ridge=mix(.5,mix(tide,slope,.61),detail);
            float angle=clamp(.20+.56*grazing+.17*(ridge-.5),0.,1.);
            vec2 mirror=vec2(uv.x+.012*detail*(tide-.5),clamp(uv.y-1.08*ray.z+.019*(ridge-.5),.05,.96));
            vec3 reflected=sfSample(mirror);
            float clear=1.-smoothstep(.000001,.000015,sfDepth(mirror));
            float warm=smoothstep(.04,.31,sourceSky.r-sourceSky.b);
            vec3 horizon=mix(vec3(.065,.16,.29),vec3(.39,.60,.71),day);
            horizon=mix(horizon,vec3(.94,.48,.21),warm*.72);
            if(cycleEnabled)horizon=skyRefl;
            vec3 sea=mix(body,horizon,angle*.76);
            sea=mix(sea,reflected,(cycleEnabled?.0:clear*.31)*angle);
            sea+=light*(ridge-.5)*(.105+.06*day);
            sea+=light*pow(max(0.,ridge-.58)*2.,3.)*(.04+.26*gold);
            lake=mix(lake,sea,(.98-.16*detail)*ocean);
        }
        if(strike>0.){
            // The glint fragments with the same wave field as the base reflection.
            float reflected=pow(max(0.,dot(incoming,source)),6.);
            // Average distant wave facets before their projection drops below one pixel.
            float facets=mix(broken,.48,smoothstep(28.,78.,rangeM));
            lake+=strike*bolt*(.026+.49*reflected)*(.2+.8*facets);
        }
        c=mix(c,lake,water);
    }
    if(water>.01 && stream){
        // Sheets scatter light down the flow instead of reflecting a horizontal sky.
        float foam=field(vec2(dot(waterPoint.xy,vec2(.026,.019)),waterPoint.z*.004+tick*1.6));
        vec3 veil=mix(vec3(.055,.15,.23),vec3(.12,.48,.53),day)+light*(.34*foam);
        c=mix(c,veil,water*waterDensity*.57);
    }
    float shaft=pow(mu,9.)*rayStrength*(.16+.84*field(ray.xy*10.+tick*.018));
    c+=light*shaft*(sky*.55+haze*1.65)*(cycleEnabled?1.:exposure*(.2+.8*day));
    if(strike>0. && sky>.0){
        float halo=pow(max(0.,dot(ray,source)),7.);
        vec3 charged=mix(vec3(.20,.29,.45),vec3(.69,.78,.96),halo);
        c=mix(c,charged,strike*sky*.55);
    }
    // Only the visible face of solid, depth-writing objects can receive a hit.
    // This branch is uniform for the whole draw. Evaluate derivatives
    // before applying the per-pixel coverage and edge masks.
    if(rain>0. || strike>0.){
        vec3 ax=axSun,ay=aySun;
        float span=max(length(ax),length(ay));
        vec3 face=cross(ax,ay);
        vec3 normal=face*inversesqrt(max(dot(face,face),1.e-12));
        if(dot(normal,ray)>0.)normal=-normal;
        if(water<.99 && depth>.000015 && dist>12.){
            float reliable=1.-smoothstep(3.,10.,span/max(.12,dist*pixel.y));
            float up=smoothstep(.22,.85,normal.z);
            vec3 halfVector=normalize(source-ray+vec3(0.,0.,.0001));
            float facing=max(0.,dot(normal,source));
            float ndh=clamp(dot(normal,halfVector),0.,1.);
            float spec=pow(ndh,32.)*.55+pow(ndh,9.)*.30;
            float hit=0.;
            if(up>.01 && rain>.0 && span<4.)hit=impact(pos,normal,ray,tick,span)*up*rain;
            float wet=rain*(.23+.77*up);
            vec3 gloss=bolt*wet*spec*.085;
            vec3 diffuse=(.09+.49*c)*facing;
            vec3 bounce=bolt*strike*(diffuse+spec*(.15+.51*wet));
            c+=(gloss+bounce+vec3(.72,.86,1.)*hit*(.22+.53*strike))*reliable*(1.-water);
        }
    }
    c+=bloom*bloomStrength*.39;
    c+=gold*vec3(1.,.51,.19)*(.095*pow(mu,36.)+.25*pow(mu,550.))*(.15+.85*sky);
    // Leave room for illuminated stucco and the lantern centres.
    vec3 excess=max(c-.81,0.);
    c=c-excess+excess/(1.+excess*4.6);
    if(rain>.0){
        vec2 curtain=screen;
        curtain.x+=screen.y*(.022*sin(tick*1.1)+.018*sin(tick*.47));
        float fall=drops(curtain*vec2(102.,15.),tick,17.,dist)*.16+drops(curtain*vec2(53.,9.)+34.,tick,12.,dist)*.22;
        fall*=1.+strike*.91;
        c+=rain*fall*vec3(.70,.84,1.)*smoothstep(80.,390.,dist);
    }
    // Preserve native snow particles and stop rain at the emitter boundary.
    c=mix(c,c*vec3(.95,.99,1.04),snow*.46);
    return clamp(mix(vec3(lum(c)),c,1.08),0.,1.);
}
