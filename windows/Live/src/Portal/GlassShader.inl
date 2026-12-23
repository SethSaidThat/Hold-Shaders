// SPDX-License-Identifier: GPL-3.0-or-later
// This string is compiled with the existing D3D11 portal composite.
R"HLSL(
float glassHash(float2 p)
{
    float3 v=frac(p.xyx*float3(.1031,.1030,.0973));
    v+=dot(v,v.yzx+33.33);
    return frac((v.x+v.y)*v.z);
}
float grain(float2 p)
{
    float2 grid=floor(p);
    float2 f=frac(p);
    f=f*f*(3-2*f);
    return lerp(lerp(glassHash(grid),glassHash(grid+float2(1,0)),f.x),
                lerp(glassHash(grid+float2(0,1)),glassHash(grid+1.),f.x),f.y);
}

// Sample two sheets in street coordinates. This is behind the glass, so
// the street can still have falling rain when a deep porch keeps the pane dry.
float flying(float2 position,float distance,float visible,float storm,bool snow,float seed)
{
    float2 q=position;
    float drift=GlassFlow.z;
    if(snow) {
        q.x+=sin(q.y*.024+GlassFlow.y*1.9+seed)*3.6;
        q+=float2(-drift*.65,GlassFlow.y*47.);
        q/=float2(12.8,15.7);
    } else {
        q.x+=q.y*.095;
        q+=float2(-drift*.18,GlassFlow.x*303.);
        q/=float2(11.,35.);
    }
    float2 cell=floor(q)+seed;
    float r=glassHash(cell);
    float2 d=frac(q)-(.16+.68*float2(glassHash(cell+12.45),glassHash(cell+3.24)));
    float2 radii=snow ? float2(.061,.057) : float2(.016,.29);
    radii*=.45+.76*r;
    float edge=length(d/radii);
    float fade=smoothstep(distance,distance+24.,visible);
    return (1.-smoothstep(.32,1.28,edge))*fade*storm*(.25+.75*r);
}

float3 streetWeather(float3 scene, float2 local, float z, float viewDistance)
{
    float wet=GlassAir.z, snow=GlassAir.w;
    if(max(wet,snow)<.004) return scene;
    float planeDepth=max(1.,GlassEye.z*GlassEye.w);
    float2 slope=(local-GlassEye.xy)/max(3.,GlassEye.z);
    float2 pos=GlassAir.xy+local*GlassEye.w;
    float visible=planeDepth*(viewDistance/max(.01,z)-1.);
    float nearLayer=GlassCoat.w<.001 ? 408. : lerp(215.,89.,GlassCoat.w);
    float farLayer=nearLayer+303.;
    float3 color=scene;
    if(snow>.003) {
        float ice=flying(pos+slope*nearLayer,nearLayer,visible,snow,true,0.)+
              .81*flying(pos+slope*farLayer,farLayer,visible,snow,true,7.1);
        float haze=snow*snow*.39*smoothstep(95.,1550.,visible);
        color=lerp(color,float3(.45,.52,.60)*GlassFlow.w,haze);
        color=lerp(color,float3(.84,.90,.96)*GlassFlow.w,saturate(ice*.87));
    }
    if(wet>.003) {
        float streak=flying(pos+slope*nearLayer,nearLayer,visible,wet,false,3.1)+
                 .67*flying(pos+slope*farLayer,farLayer,visible,wet,false,9.);
        color=lerp(color,float3(.57,.65,.72)*GlassFlow.w,saturate(streak*.55));
    }
    return color;
}

#ifndef WINDOWS_NG_PORTABLE
// A pixel offset in the portal's render target. Never sample over a pane
// boundary or outside the viewport on close approaches.
float3 throughGlass(int2 px,float2 offset,float depth,float margin)
{
    int2 at=clamp(px+int2(round(offset*saturate(margin*.5))),int2(0,0),int2(ViewSize.xy)-1);
    float3 color=Portal.Load(int3(at,0)).rgb;
#ifdef DOOR_CS_COLOR
    return DoorStore(GlassCoat.w<0. ? color : Fogged(DoorToWorld(color),depth));
#else
    return GlassCoat.w<0. ? color : Fogged(color,depth);
#endif
}

#endif
// Variable-length tracks. Falling beads leave a thinner, wavering trail above
// them. The coordinate system is in model units with positive Y pointing up.
float4 runoff(float2 p,float t,float density,float aa)
{
    float column=floor(p.x/5.6);
    float r=glassHash(float2(column,11.7));
    float y=p.y+t*(10.+r*22.)+r*71.;
    float2 id=float2(column,floor(y/40.));
    float v=glassHash(id);
    float x=frac(p.x/5.6)*5.6-1.1-3.4*glassHash(id+7.1);
    x+=sin(p.y*.27+column)*.19+sin(p.y*.071+v*52.)*.30;
    float dy=frac(y/40.)*40.-2.;
    float size=(.26+.31*glassHash(id+2.))*(.70+.48*density);
    float2 b=float2(x,dy*.57);
    float drop=1.-smoothstep(size-aa,size+aa,length(b));
    float tail=(1.-smoothstep(.06,.17+aa,abs(x)))*smoothstep(0.,.65,dy)*
        (1.-smoothstep(2.,10.+24.*v,dy));
    float activity=smoothstep(v-.06,v+.11,density)*smoothstep(0.,.17,density);
    return float4(b/max(size,.1)*drop + float2(x*tail*3.,0.),drop,tail)*activity;
}
float3 wetSurface(float3 scene,float2 p,float wet,float drops,float margin,float aa,int2 px,float depth)
{
    float2 grid=p/2.36;
    float2 cell=floor(grid);
    float r=glassHash(cell);
    float2 d=(frac(grid)-.19-.62*float2(glassHash(cell+3.),glassHash(cell+19.)))*2.36;
    float age=frac(GlassLens.z*(.068+.10*r)+glassHash(cell+18.));
    float beadSize=(.095+.24*r)*(.66+.6*wet)*(.6+.56*smoothstep(.03,.76,age));
    float bead=(1.-smoothstep(beadSize-aa,beadSize+aa,length(d)))*
               smoothstep(r-.12,r+.12,.20+wet)*smoothstep(0.,.12,age)*(1.-smoothstep(.75,1.,age));
    bead*=saturate(wet*6.);
    float4 runner=runoff(p,GlassFlow.x,.80*drops+.20*wet,aa);
    float2 grad=runner.xy+d*bead/max(.14,beadSize);
    float cover=saturate(runner.z+bead+runner.w*.72);
    float soft=wet*wet*(.11+.21*grain(p*.12));
    float3 base=lerp(scene,scene*float3(.78,.85,.94)+.13,soft);
    float3 lens=throughGlass(px,grad*7.,depth,margin);
    float shine=saturate(dot(grad,float2(.54,-.84)));
    float shadow=saturate(dot(grad,float2(-.54,.84)));
    float pin=pow(saturate(shine*1.36),5.);
    float3 water=lerp(base,lens,.85*cover)*(1.-.34*shadow-.13*cover);
    water+=float3(.70,.83,.91)*(.56*pin+.12*shine+.115*runner.w)*GlassFlow.w;
    return lerp(scene,water,1.-smoothstep(.35,1.15,aa));
}

// Faceted frost, with a spine, feathered branches and finer cross needles.
// The two overlapping scales are locked to the sash, not the screen.
float feather(float2 p,float span,float aa)
{
    float2 tile=floor(p/span);
    float2 a=frac(p/span)-.5;
    float r=glassHash(tile+9.1);
    float sn,cs;
    sincos(6.283185*r,sn,cs);
    a+=(r-.5)*float2(.13,-.085);
    float2 q=float2(a.x*cs+a.y*sn,a.y*cs-a.x*sn)*(.99+.38*frac(r*17.27));
    q.x+=(r-.5)*.35*q.y*q.y;
    float x=abs(q.x);
    float y=q.y-x*(.67+.17*r);
    float px=max(.0015,aa/span);
    float edge=(.22-.34*abs(y+.13))*(.74+.25*r);
    float weight=saturate((edge-x)/(.098+px));
    weight*=smoothstep(-.46,-.29,y)*(1.-smoothstep(.28,.47,y));
    float shaft=1.-smoothstep(.001,.006+px,x);
    float stripe=y*(17.+13.*r)+.18*sign(q.x)+sin(31.*y+11.*r)*.14;
    weight*=.43+.57*glassHash(float2(floor(stripe+.5)+r,sign(q.x)));
    float sliver=abs(frac(stripe+.5)-.5);
    float arm=1.-smoothstep(.025,.15+14.*px,sliver);
    float sub=abs(frac((x+.47*y)*48.+.13)-.5);
    float barb=(1.-smoothstep(.02,.15+15.*px,sub))*(1.-smoothstep(.02,.37,sliver));
    return weight*max(shaft,.78*arm+.39*barb)*(1.-smoothstep(.008,.026,px));
}

#ifndef WINDOWS_NG_PORTABLE
// The strip follows the contours in SillSnow.h. Its top receives sky
// light, the front scatters a cooler blue and the underside is sheltered.
Pixel snowPixel(Vertex v)
{
    float arc=-1.-v.scale.y;
    float2 loc=float2(v.scale.x,arc*.88)+GlassLens.w*float2(9.4,3.1);
    float px=max(fwidth(loc.x),fwidth(loc.y));
    float soft=grain(loc*.46)-.5;
    float grit=grain(loc*1.64)-.5;
    float grainy=(grain(loc*5.3)-.5)*(1.-smoothstep(.09,.42,px));
    float lip=smoothstep(4.7,8.9,arc+soft+grit*.6);
    float3 powder=lerp(float3(.65,.71,.77),float3(.39,.47,.55),lip);
    float gleam=smoothstep(.39,.50,grainy)*(.42+soft)*(1.-lip);
    // GlassLens.y is the light reaching this ledge. Occlude the
    // contact line and the skirt without darkening frost or the scene.
    float slope=arc+.76*soft+.4*grit;
    float contact=lerp(.76,1.08,smoothstep(-.2,1.6,slope));
    float foot=lerp(1.,.44,smoothstep(2.1,8.6,slope));
    powder=(powder+.14*soft+.12*grit+.16*grainy+.12*gleam)
           *GlassFlow.w*GlassLens.y*contact*foot;
    Pixel result;
#ifdef DOOR_CS_COLOR
    powder = DoorRecall(powder);
#endif
    result.color=float4(Fogged(powder,v.depth),1.);
    result.depth=v.position.z;
    result.motion=0.;
    // Use the position of the snow itself, never the room behind it.
    if(GlassCoat.w>=0.) {
        float2 ndc=v.position.xy/ViewSize.xy*float2(2.,-2.)+float2(-1.,1.);
        float4 world=mul(float4(ndc,v.position.z,1.),InverseViewProj);
        world/=max(world.w,1.e-7);
        float4 now=mul(world,ViewProj);
        float4 prior=mul(float4(world.xyz+EyeDelta.xyz,1.),PreviousViewProj);
        if(min(prior.w,now.w)>.001)
            result.motion=float2(-.5,.5)*(now.xy/now.w-prior.xy/prior.w);
    }
    return result;
}

#endif
// The inner face sees the back of the bank through the glass. A viewer
// looking down can see over the crest. Clip this image to the real sash.
float2 backOfBank(float rise,float reach,float y,float slope,float aa,float inset)
{
    float height=rise+inset;
    float peak=max(rise,max(.51*height+.56*reach*slope,.09*height+.91*reach*slope)-inset);
    float base=smoothstep(-aa,aa,y);
    return float2(base*(1.-smoothstep(peak-aa,peak+aa,y)),smoothstep(.91*rise-aa,rise+aa,y));
}

// Ice spreads from the cold rim along branching fractures.
float3 icySurface(float3 scene,float2 p,float2 uv,float2 size,float border,float bar,float barY,
                  float2 seed,int2 px,float depth,float aa)
{
    float amount=GlassCoat.z, bank=GlassCoat.y;
    float2 s=p+seed;
    float broad=grain(s*.078);
    float2 warped=s+float2(broad,grain(s*.113+7.1))*3.9;
    float coarse=grain(warped*.27), mid=grain(warped*.69);
    float fine=lerp(grain(s*2.6),.5,saturate(aa*1.8));
    float2 axis=float2(.873*s.x-.488*s.y,.488*s.x+.873*s.y);
    float2 branches=float2(broad-.5,coarse-.5);
    float veins=max(feather(s+branches*.50,11.8,aa),feather(axis+branches.yx*.28+13.,7.6,aa)*.86);
    veins*=.36+.55*mid;
    float strands=grain(float2(axis.x*1.92,axis.y*.31)+broad);
    float crystal=.32*coarse+.23*mid+.235*fine+.145*strands+.07*veins;
    float width=min(size.x,size.y);
    float frostReach=width*(.035*amount+.39*amount*amount);
    float lip=min(border,bar);
    float irregular=(broad-.5)*width*.30+(crystal-.5)*width*.22-veins*width*.108;
    float crystals=1.-smoothstep(frostReach-1.6,frostReach+1.1,lip+irregular*sqrt(amount));
    float mist=1.-smoothstep(frostReach*.55,frostReach+width*.25,lip+irregular);
    float thick=crystals*(.27+.52*crystal+.21*veins);
    float rime=saturate((thick+.19*mist)*smoothstep(0.,.28,amount));
    float light=saturate(dot(scene,float3(.21,.71,.08)));
    float sparkle=.15*fine+.21*veins+.056*strands;
    float3 ice=float3(.70,.83,.94)*(.37+.38*crystal+sparkle+.18*light);
    ice*=GlassFlow.w;
    float2 offset=float2(mid-.5,coarse-.5)*rime*8.;
    float3 blur=throughGlass(px,offset,depth,border);
    float3 result=lerp(lerp(scene,blur,.63*rime),ice,rime);
    if(bank>.018) {
        float u=uv.x,phase=GlassLens.w;
        float edge=2.*u-1.;
        float crest=.81+.18*edge*edge+.26*sin(14.*u+phase)+.17*sin(31.*u-2.3*phase)
                   +.069*sin(68.*u+phase*3.)+.027*sin(131.*u+phase);
        float fill=saturate((bank-.018)/.982);
        float pile=(.054+.085*fill)*min(size.y,82.)*fill*crest;
        if(GlassEye.w<0.) {
            float dist=min(p.y-.94*pile,barY>=0. ? barY-.35*pile : 1000.);
            result*=1.-.18*smoothstep(0.,.23,fill)*(1.-smoothstep(-.1,1.8,dist));
        } else {
            float slope=clamp((GlassEye.y-(uv.y-.5)*size.y)/max(3.,GlassEye.z),0.,2.);
            float reach=sqrt(fill)*clamp(.50+.38*crest+.14*sin(35.*u+phase)
                +.067*sin(86.*u-phase)+.046*sin(192.*u),.28,1.05);
            float2 ledge=Loft.w<0. ? float2(0.,0.) : Loft.xy;
            float run=ledge.y>0. ? ledge.y : 4.1;
            float2 sill=backOfBank(pile,reach*run,p.y,slope,aa,ledge.x);
            float2 rail=barY>=0. ? backOfBank(pile*.37,reach*1.45,barY,slope,aa,0.) : float2(0.,0.);
            float2 layer=sill.x>rail.x ? sill : rail;
            float3 powder=lerp(float3(.48,.59,.70),float3(.66,.75,.83),layer.y);
            powder*=GlassFlow.w*lerp(.55,1.,GlassLens.y)*(.91+.13*coarse+.10*fine+.04*light);
            result=lerp(result,powder,layer.x*smoothstep(.0,.09,fill));
        }
    }
    return result;
}

)HLSL"
R"HLSL(
// Each small piece of glass has a different cast and slight curvature.
// All variation is anchored to the glass and fades below pixel resolution.
float3 oldGlass(float3 scene,float2 p,float2 piece,float2 seed,float edge,float corner,float pixel,
                int2 px,float depth,bool outside)
{
    float detail=1.-smoothstep(.26,1.7,pixel);
    float2 id=piece+seed;
    float hue=glassHash(id);
    float2 tilt=float2(glassHash(id+7.4),glassHash(id-6.2))-.5;
    float2 q=p+seed;
    float broad=grain(q*.073+tilt*3.)-.5;
    float stria=sin(q.y*.58+q.x*.128+broad*4.+tilt.y*3.5);
    float bow=sin(q.x*.232-q.y*.086+tilt.x*4.+broad*2.);
    float pull=grain(q*float2(.71,.19)+broad*2.)-.5;
    float fold=grain(q*float2(.18,.53)+tilt*3.)-.5;
    float2 wave=float2(bow*.83+broad*1.25+pull*.6,stria*.48+broad+fold*.8);
    float2 offset=(wave+tilt*2.1)*min(6.,.73/max(.04,pixel))*detail;
    offset.x*=outside ? -1. : 1.;
    if(detail>.035 && edge>.04) {
        float3 bent=throughGlass(px,offset,depth,edge);
        scene=lerp(scene,bent,.88*detail);
    }
    // The west gallery floor passes through the wall behind the glass.
    // Close the missing end grain from the wall to the near clip plane,
    // using room coordinates so the edge stays put when the camera turns.
    if (Loft.w>0.) {
        float glassZ=Loft.x+(p.y/GlassAir.w-.5)*abs(Debug.w)*abs(GlassEye.w);
        float clipZ=lerp(Loft.y,glassZ,EyeDelta.w/max(.01,depth*abs(GlassEye.w)));
        float gap=max(min(glassZ,clipZ),-max(glassZ,clipZ))-5.6;
        float feather=max(.35,fwidth(glassZ)*.75);
        float face=1.-smoothstep(-feather,feather,gap);
        float2 wood=float2(Loft.z+p.x,clamp(glassZ,-5.,5.));
        float grainLight=grain(wood*float2(.095,1.2))*.45+grain(wood*float2(.027,.25))*.55;
        float rim=1.-smoothstep(.0,1.,abs(glassZ-4.25));
        float3 oak=lerp(float3(.058,.055,.041),float3(.155,.137,.097),grainLight)+.041*rim;
        scene=lerp(scene,oak,face);
    }
    float density=saturate(.38+.58*hue+.25*broad);
    float3 cast=lerp(float3(.76,.979,.89),float3(1.,.917,.72),smoothstep(.50,.98,hue));
    scene*=lerp(float3(1.,1.,1.),cast,.32+.68*density);
    const float3 daylight=float3(.68,.82,.79)*GlassFlow.w;
    float2 eye=GlassEye.xy/max(8.,GlassEye.z);
    float stripe=1.-smoothstep(.025,.135,abs(.50*wave.x+.18*wave.y+tilt.x+.28*eye.x+.11*eye.y));
    float shine=(.009+.032*stripe+.007*stria+.012*fold)*detail;
    // Sparse lenticular bubbles catch a pin of daylight along one edge.
    float2 tile=floor(q/5.3);
    float2 local=frac(q/5.3)-.18-.64*float2(glassHash(tile+3.4),glassHash(tile+7.2));
    local.x+=local.y*.56*tilt.y;
    local*=float2(4.5,7.9);
    float radius=length(local);
    float aa=clamp(pixel*.60,.028,.25);
    float shell=(1.-smoothstep(.037,.037+aa,abs(radius-(.10+.19*glassHash(tile+1.8)))))*
        step(.64,glassHash(tile+11.8))*(1.-smoothstep(.10,.43,pixel));
    float thickness=1.-smoothstep(.05,1.24,edge);
    scene*=1.-.25*shell-.15*thickness;
    scene+=daylight*(shine+.19*shell*saturate(local.y*5.)+.018*thickness);

    // Soot collects in the putty. Ragged deposits and vertical water
    // stains follow the pane, with a heavier crust in the joints.
    float stains=grain(q*float2(1.1,.23)+broad);
    float crust=grain(q*.81+float2(pull,fold));
    float grit=lerp(grain(q*3.45),.5,smoothstep(.1,.43,pixel));
    float pockets=saturate(.70*crust+.29*stains+.26*(grit-.5));
    float reach=.72+1.85*pockets+corner*1.22+.95*broad+.42*tilt.x;
    float margin=1.-smoothstep(.10,max(.25,reach),edge);
    float stain=1.-smoothstep(.1,max(.35,reach*1.85),edge);
    float dust=saturate((margin*(.46+.64*pockets)+stain*.26*pockets)*(.5+.5*detail));
    float speck=smoothstep(.66,.85,grit+.13*crust)*stain*detail;
    float3 dirt=lerp(float3(.040,.029,.016),float3(.245,.192,.107),saturate(pockets*1.4-.31));
    dirt*=.36+.64*GlassFlow.w;
    return lerp(scene,dirt,saturate(dust+.52*speck));
}

// The street model splits one Whiterun transom into three pointed lights.
// Measure the nearest light in the original continuous room coordinates.
// Positive distances are inside the glass. The jambs are shared by the wood,
// the putty and the frost without restarting the view or lattice at each one.
float transomEdge(float2 uv,float2 size)
{
    float2 joint=float2(Loft.x+Loft.y,Loft.z-Loft.w)*.5;
    bool left=uv.x<joint.x, right=uv.x>joint.y;
    float2 span=left ? float2(0.,Loft.x) : right ? float2(-Loft.w,1.) : Loft.yz;
    float halfSpan=(span.y-span.x)*.5;
    float x=abs(uv.x-(span.x+span.y)*.5);
    float r=saturate(x/max(.0001,halfSpan));
    // The measured peak is 15 above centre, with the sill 14.1 below.
    // Match GlassArch's slightly wider shoulder on the middle light.
    float3 profile=left || right ? float3(.054,9.04,3.61) : float3(.071,9.14,3.63);
    float top=lerp(15.,profile.y,saturate((r-profile.x)/(.55-profile.x)));
    top=lerp(top,profile.z,saturate((r-.55)/.45));
    float roof=((top+14.1)/29.1-uv.y)*size.y;
    return min((halfSpan-x)*size.x,roof*.67);
}

float3 transomWood(float2 p,float2 seed,float edge,float aa)
{
    // A discard would expose the original glowing rectangular window.
    float2 wood=p+seed;
    float tone=grain(wood*float2(.26,.028));
    float fibre=grain(wood*float2(1.35,.085)+tone*1.2);
    float3 timber=lerp(float3(.050,.043,.032),float3(.162,.146,.113),
                       .58*tone+.42*lerp(fibre,.5,saturate(aa)));
    float bevel=1.-smoothstep(.18,.64+aa,abs(edge+1.25));
    float seam=smoothstep(-1.-aa,aa,edge);
    return (timber*(1.-.65*seam)+.044*bevel)*(.42+.58*GlassFlow.w);
}

float3 weatherGlass(Vertex v,float3 source,int2 px,float distance)
{
    bool outside=GlassEye.w<0.;
    float2 size=abs(Debug.zw), uv=v.pane;
    // The original farmhouse-style transom is one textured quad. Keep the
    // wooden surround and rails and reveal the same scene through all lights.
    bool trio=ArchStops.w== -4.;
    bool mirrorFoot=ArchStops.w== -3.;
    bool quarter=ArchStops.w== -5. || ArchStops.w== -6.;
    // A few Windhelm crowns sit below the survey rectangle's upper edge.
    // Their fitted lift is negative, but their curve still clips the corners.
    bool arched=GlassArch.x!=0. || mirrorFoot || quarter;
    float head=0.;
    if(arched) {
        // Cut the single continuous view to the actual glass silhouette.
        // Restore the original pane coordinates above the sill so the lead,
        // rain and frost line up through the spring of the arch.
        float radial=abs(2.*uv.x-1.);
        uv.y*=1.+GlassArch.x/size.y;
        float y=(uv.y-1.)*size.y;
        // Volkihar has matching tips. Reflect only the edge distance so
        // the glass, frost and rain keep their original orientation.
        if(mirrorFoot) y=(abs(uv.y-.5)-.5)*size.y;
        // Keep original leading between separate lights. Wide Solitude
        // panels have four small openings under the painted crown.
        if(ArchStops.w>0. && size.x>20.) {
            float x=radial*size.x*.5;
            radial=min(abs(x-7.2),abs(x-(outside ? 21. : 21.9)))/6.5759;
        }
        float rise=GlassArch.x+dot(GlassArch.yzw,max(0.,radial-ArchStops.xyz));
        if(ArchStops.w>0.) {
            if(y<=0.) rise=0.;
            else clip(y-ArchStops.w);
        }
        if (quarter) {
            // The stone arch follows five 15-degree chords. Measure from
            // the low jamb to preserve the straight divider and flat sill.
            float fromJamb=(ArchStops.w== -5. ? uv.x : 1.-uv.x)*size.x;
            bool upper=size.y<120.;
            float ratio=outside ? .9148 : 1.;
            float radius=(upper ? 94.85 : 172.48)*ratio;
            float d=(fromJamb+.10)/radius;
            float z=min(7.59575*d,.25882+2.41421*(d-.03407));
            z=min(z,min(.50+1.30323*(d-.13397),.707107+.76733*(d-.292893)));
            z=min(z,.866025+.41421*(d-.5));
            float spring=(upper ? -38.47 : -86.10)*ratio;
            rise=spring+radius*z-.5*size.y-.16;
        }
        head=(rise-y)/size.y;
        if(ArchStops.w== -2.) {
            // The two narrow lights beside a Whiterun doorway have
            // pointed feet and flared shoulders. Cut in each face's own
            // coordinates before remapping to the shared glass pattern.
            float x=radial*size.x*.5, z=(uv.y-.5)*size.y;
            float jamb=outside
                ? 8.823+max(0.,max(1.12*(z-27.91),1.125*(-z-27.158)))
                : 10.235+max(0.,max(1.335*(z-32.895),1.267*(-z-32.)));
            float foot=outside
                ? .74*x+.62*max(0.,x-2.467)+.988*max(0.,x-9.335)
                : 1.04*x+.506*max(0.,x-6.963)+1.915*max(0.,x-10.785);
            head=min(head,min(jamb-x,uv.y*size.y-foot)/size.y);
        }
        clip(head);
    }
    if(outside) {
        if(!arched && !trio && Debug.z>0. && Debug.w>0.) {
            float roof=GlassAir.y-GlassAir.x<.5 ? .84 : .09;
            clip(1.-roof*abs(uv.x-.5)-uv.y);
        }
        // The street sees the other face of the same pane. Map each
        // peaked light to its own part of the wider indoor transom.
        uv.x=lerp(GlassAir.y,GlassAir.x,uv.x);
        size=GlassAir.zw;
    }
    float2 p=uv*size;
    float2 border=min(p,size-p);
    if(arched) {
        border.y=min(p.y,head*size.y);
        if(outside) border.x=min(v.pane.x,1.-v.pane.x)*abs(Debug.z);
    }
    float width=min(border.x,border.y);
    float pxSize=max(fwidth(p.x),fwidth(p.y));
    float aa=clamp(pxSize*.48,.035,1.3);
    float2 seed=GlassLens.w*float2(13.8,8.97);
    bool transom=Loft.w<0.;
    float reveal=1000.;
    [branch] if(transom) {
        reveal=transomEdge(uv,size);
        width=max(0.,min(width,reveal));
    }
    float2 piece=float2(0.,0.);
    float bar=1000.,barY=-1.,lead=0.,cameEdge=0.;
    float glassEdge=width,corner=0.;
    if(outside && !arched && !trio && Debug.z>0. && Debug.w>0.) {
        float peak=GlassAir.y-GlassAir.x<.5 ? .84 : .09;
        float top=(1.-peak*abs(v.pane.x-.5)-v.pane.y)*size.y;
        glassEdge=min(glassEdge,min(top,min(v.pane.x,1.-v.pane.x)*abs(Debug.z)));
    }
    if (trio) {
        // Each wall uses a different crop of the painted transom. Evaluate
        // its edges before mirroring the street UV for the weather coating.
        float dx=v.pane.x-.5;
        float spacing=outside ? .307 : .310;
        float slot=clamp(round(dx/spacing),-1.,1.);
        float u=abs(dx-slot*spacing);
        float y=v.pane.y;
        float bottom=outside ? .273 : .147;
        float crossbar=outside ? .565 : .568;
        float roof=(outside ? .763 : .837)-(outside ? 1.67 : 2.07)*u-4.8*u*u;
        float2 frameDist=float2(.096-u,min(y-bottom,roof-y))*size;
        float2 timberDist=(abs(float2(u,y-crossbar))-float2(.008,.015))*size;
        float margin=min(min(frameDist.x,frameDist.y),min(timberDist.x,timberDist.y));
        clip(margin);
        glassEdge=width=margin;
        piece=float2(slot*2.+step(slot*spacing,dx),step(crossbar,y));
        barY=timberDist.y;
        bar=min(timberDist.x,timberDist.y);
        p.y-=bottom*size.y;
    } else if (ArchStops.w== -1.) {
        // College windows have a circular light above four rectangular
        // lights. The tall hall bays repeat the lower grid. Work down from
        // each face's own peak so the crown joins its frame on either side.
        float down=(1.-v.pane.y)*(abs(Debug.w)+GlassArch.x);
        float x=abs(v.pane.x-.5)*abs(Debug.z);
        float ring=length(float2(x,down-23.5))-26.;
        float fork=length(float2(x-3.,max(0.,53.-down)))-28.5;
        float stem=min(max(x,49.-down),max(abs(fork),33.-down));
        float row=max(0.,round((down-53.)/39.2));
        float dy=53.+row*39.2-down;
        // The forks end at the outside of the ring. Continuing their
        // distance field inside leaves two dirt streaks across the light.
        float seam=abs(ring)-2.25;
        if(ring>0.) seam=min(seam,min(stem,abs(dy))-1.55);
        lead=.96*(1.-smoothstep(-aa,aa,seam));
        cameEdge=1.-smoothstep(.15,.65+aa,abs(seam+.42));
        bar=max(0.,seam);
        barY=dy-1.55;
        glassEdge=min(glassEdge,bar);
        float column=(uv.x<.5 ? -1. : 1.)*(fork>0. ? 2. : 1.);
        piece=ring<0. ? float2(0.,-1.) : float2(column,floor((down-53.)/39.2)+1.);
    } else if (Debug.z<0.) {
        float2 delta=abs(uv-.5);
        float2 edge=float2(.432,.424)-delta;
        float2 mask=abs(float2(delta.x,uv.y)-float2(.167,.505))-float2(.022,.025);
        float2 gap=min(edge,mask)*size;
        if(outside) {
            // Keep the timber surround. The painted muntins are under
            // the outer coating, including the top of the cross-rail.
            clip(min(edge.x,edge.y));
            lead=1.-smoothstep(-aa,aa,min(gap.x,gap.y));
        } else {
            clip(min(gap.x,gap.y));
        }
        width=max(0.,min(gap.x,gap.y));
        piece=floor(uv*float2(3.,2.));
        glassEdge=width;
        corner=1.-smoothstep(.2,3.,max(gap.x,gap.y));
        barY=p.y-size.y*.53;
        p.y-=size.y*.076;
    } else if (Debug.w>0.) {
        float2 latticePos=float2(p.x+p.y*.77,p.x-p.y*.77);
        latticePos+=.71*(float2(grain((p+seed)*.084),grain((p-seed)*.063))-.5);
        float2 d=abs(frac(latticePos/16.25)-.5)*16.25;
        float seam=min(d.x,d.y);
        piece=floor(latticePos/16.25+.5);
        glassEdge=min(glassEdge,max(0.,seam-.42));
        corner=1.-smoothstep(.5,3.4,max(d.x,d.y));
        float lattice=1.-smoothstep(.48-aa,.48+aa,seam);
        cameEdge=(1.-smoothstep(.04,.11+aa,abs(seam-.31)))*(1.-smoothstep(.25,.90,aa));
        if(size.y>140.) {
            float dy=p.y-size.y*.45;
            barY=dy-1.4;
            bar=max(0.,abs(dy)-1.4);
            glassEdge=min(glassEdge,bar);
            lead=1.-smoothstep(1.-aa,1.7+aa,abs(dy));
        }
        lead=max(lead,.91*lattice);
    }
)HLSL"
R"HLSL(
    if (quarter) {
        // Fanlight spokes run from the inner ring into the outer stone arch.
        // Use each side's own coordinates before the weather UV mirror.
        float2 span=abs(Debug.zw);
        float qscale=outside ? .9148 : 1.;
        float radius=(span.y<120. ? 94.85 : 172.48)*qscale;
        float spring=(span.y<120. ? -38.47 : -86.10)*qscale;
        float jamb=(ArchStops.w== -5. ? v.pane.x : 1.-v.pane.x)*span.x;
        float2 q=float2(radius-jamb,(v.pane.y-.5)*span.y-spring);
        float r=length(q);
        float2 spoke=float2(.5*q.x-.866025*q.y,.866025*q.x-.5*q.y);
        float ring=abs(r-.56*radius);
        float joint=min(ring,max(.56*radius-r,min(abs(spoke.x),abs(spoke.y))));
        joint=min(joint,abs(q.y-.093*radius));
        float leadWidth=max(.65,radius*.0062);
        float aaQ=clamp(fwidth(q.x)*.4+fwidth(q.y)*.4,.035,1.1);
        lead=1.-smoothstep(leadWidth-aaQ,leadWidth+aaQ,joint);
        cameEdge=1.-smoothstep(0.,.31+aaQ,abs(joint-leadWidth*.61));
        piece=float2(step(0.,spoke.x)+step(0.,spoke.y),step(r,.56*radius));
        width=glassEdge=min(width,max(0.,joint-leadWidth));
    }
    float3 glass=oldGlass(source,p,piece,seed,glassEdge,corner,pxSize,px,v.depth,outside);
    if(outside) {
        // Preserve hue and the room's shadows while rolling off the sun
        // seen through two facing panes. Apply before reflections and ice.
        if (Loft.w==0. && (Loft.z==1. || Loft.z==3.)) {
            float knee=Loft.z==3. ? .18 : .20;
            float slope=Loft.z==3. ? 2.20 : 1.72;
            float peak=max(glass.r,max(glass.g,glass.b));
            float excess=max(0.,peak-knee);
            glass*=min(1.,(knee+excess/(1.+excess*slope))/max(.001,peak));
        }
        // The game draws the storm on the viewer's side. Keep the shop
        // interior dry and let a little sky light catch the outer glass.
        float incidence=GlassEye.z/max(1.,length(GlassEye.xyz));
        float glint=.025+.16*pow(saturate(1.-incidence),3.);
        glass=lerp(glass,float3(.42,.53,.64)*GlassFlow.w,glint);
    } else {
        glass=streetWeather(glass,(uv-.5)*size,v.depth,distance);
    }
    glass+=.004;
    float rim=1.-smoothstep(0.,5.,width);
    float3 frame=float3(.023,.022,.019)+float3(.036,.042,.039)*cameEdge*GlassFlow.w;
    // Looking in, the coating faces the viewer. Looking out, the lead
    // and wooden crossbars stand between the viewer and the weather.
    if(outside) glass=lerp(glass*(1.-.10*rim),frame,lead);
    if (GlassCoat.x>.003 || GlassLens.x>.003)
        glass=wetSurface(glass,p+seed,GlassCoat.x,GlassLens.x,width,aa,px,v.depth);
    if (GlassCoat.z>.003 || GlassCoat.y>.003)
        glass=icySurface(glass,p,uv,size,width,bar,barY,seed,px,v.depth,aa);
    // Project the inner and outer lips of the tower's leaded surround
    // along the actual arch, including the two sloping shoulders.
    if (!outside && Loft.w==0. && Loft.z==2.) {
        float bevel=1.-smoothstep(.18,.55+aa,abs(width-1.35));
        frame*=.48+1.42*bevel;
        lead=max(lead,1.-smoothstep(2.85-aa,2.85+aa,width));
    }
    float3 result=outside ? glass : lerp(glass*(1.-.10*rim),frame,lead);
    if(GlassCoat.w<0.) {
        float amount=max(max(GlassCoat.x,GlassLens.x),max(GlassCoat.y,GlassCoat.z));
        result=lerp(source,result,smoothstep(.005,.14,amount));
    }
    [branch] if(transom && reveal<aa)
        result=lerp(transomWood(p,seed,reveal,aa),result,smoothstep(-aa,aa,reveal));
    return result;
}
)HLSL"

