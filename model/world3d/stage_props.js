// Metres, Y up. The same meshes are used for merchandising, inserts and character props.
import * as T from "three";

const materials = new Map();
function finish(color, roughness = .58, metalness = 0) {
    const key = [color, roughness, metalness].join("/");
    if (!materials.has(key)) materials.set(key, new T.MeshStandardMaterial({color, roughness, metalness}));
    return materials.get(key);
}
const gold = finish(0xd7ad64, .25, .65);
const cream = finish(0xf6e6ce);
const pearl = finish(0xfff4e3, .23, .13);
const dark = finish(0x30202a);
function add(parent, shape, mat, x, y, z) {
    const o = new T.Mesh(shape, mat);
    o.position.set(x, y, z);
    o.castShadow = o.receiveShadow = true;
    parent.add(o);
    return o;
}
function box(g, mat, x, y, z, w, h, d) {
    return add(g, new T.BoxGeometry(w, h, d), mat, x, y, z);
}
function round(g, mat, x, y, z, w, h, d) {
    const o = add(g, new T.SphereGeometry(1, 16, 10), mat, x, y, z);
    o.scale.set(w, h, d);
    return o;
}
function cylinder(g, mat, x, y, z, top, base, height) {
    return add(g, new T.CylinderGeometry(top, base, height, 36), mat, x, y, z);
}

// Sweep an asymmetric last from the heel counter to the pointed toe. The centre
// stays open above the insole, with only the toe box and counter closed.
export function pump(color = 0x791634, straps = true) {
    const shoe = new T.Group();
    const leather = finish(color, .27, .08);
    const stations = [
        [-.133,.004,.094,.155],[-.124,.024,.094,.154],[-.108,.033,.094,.148],
        [-.083,.035,.092,.125],[-.058,.034,.084,.106],[-.03,.032,.066,.086],
        [.012,.034,.033,.054],[.038,.041,.013,.043],[.062,.046,.006,.053],
        [.084,.043,.005,.046],[.112,.032,.007,.036],[.145,.01,.012,.024],[.154,.001,.016,.02]
    ];
    function surface(mat, section) {
        const verts = [], indices = [];
        stations.forEach(([x, w, base, rim], i) => {
            const row = section(w, base, rim, i);
            row.forEach(([z,y], j) => {
                const b = verts.length / 3, a = b - row.length;
                verts.push(x,y,z);
                if (i && j) indices.push(a-1,a,b,b,b-1,a-1);
            });
        });
        const geo = new T.BufferGeometry();
        geo.setAttribute("position",new T.Float32BufferAttribute(verts,3));
        geo.setIndex(indices);
        geo.computeVertexNormals();
        const both = mat.clone();
        both.side = T.DoubleSide;
        add(shoe, geo, both, 0,0,0);
    }
    surface(dark,(w,b)=>[[-w,b],[-w,b-.005],[w,b-.005],[w,b]]);
    surface(finish(0xd79463),(w,b)=>[[-w,b+.002],[w,b+.002]]);
    for (const sign of [-1,1]) {
        surface(leather,(w,b,h,i)=>{
            const edge = w * sign;
            const lip = i<2 || i>=8 ? 0 : edge * .94;
            return [[edge,b],[edge*1.04,b+(h-b)*.55],[edge*.95,h-.008],[lip,h]];
        });
    }
    cylinder(shoe,leather,-.108,.064,0,.026,.006,.058);
    cylinder(shoe,leather,-.108,.023,0,.008,.004,.044);
    cylinder(shoe,gold,-.108,.004,0,.005,.005,.008);
    if (straps) {
        for (let i=0;i<20;i++) {
            const a = i * Math.PI / 10;
            round(shoe,pearl,-.092+.042*Math.cos(a),.156,.039*Math.sin(a),.0064,.0064,.0064);
        }
        box(shoe,leather,-.132,.145,0,.006,.03,.014);
    }
    return shoe;
}

// Curved, overlapping petals. Bake one reusable mesh per colour ring so a
// cascade of sugar flowers doesn't require a draw call for every petal.
const petals=new Map();
function rose(parent, radius, blush) {
    const flower=new T.Group();
    parent.add(flower);
    flower.scale.setScalar(radius);
    const colors=blush ? [0xa44b59,0xd97580,0xe89c99,0xf6c0b9] :
        [0x680a24,0x990c26,0xbf152e,0xdf2841];
    for(let ring=0;ring<4;ring++) {
        if(!petals.has(ring)) {
            const vertices=[], triangles=[];
            const count=3+ring;
            for(let k=0;k<count;k++) {
                const start=vertices.length/3;
                for(let row=0;row<=5;row++) {
                    const v=row/5;
                    for(let col=0;col<=10;col++) {
                        const u=col/5-1;
                        const angle=2*Math.PI*k/count+ring*1.52+u*(.29+v*.78)*4.2/count;
                        const rim=Math.max(0,v-.75);
                        const r=(.115+ring*.164)*(.55+.45*v)+(.16+.075*ring)*v*v+.51*rim-.09*u*u+.058*u;
                        const y=-.37+v*(1.20-ring*.14)-.21*u*u*v-.16*rim;
                        vertices.push(r*Math.sin(angle),y,r*Math.cos(angle));
                        if(row && col) {
                            const a=start+row*11+col;
                            triangles.push(a-12,a-11,a,a-12,a,a-1);
                        }
                    }
                }
            }
            const geo=new T.BufferGeometry();
            geo.setAttribute("position",new T.Float32BufferAttribute(vertices,3));
            geo.setIndex(triangles);
            geo.computeVertexNormals();
            petals.set(ring,geo);
        }
        const mat=finish(colors[ring],.73);
        mat.side=T.DoubleSide;
        add(flower,petals.get(ring),mat,0,0,0);
    }
    return flower;
}

function flowers(color, count) {
    const g = new T.Group();
    const leaf = finish(0x315e3b);
    const bouquet=count===12;
    if(bouquet) {
        cylinder(g,finish(0x261d25),0,.126,0,.127,.046,.252);
        cylinder(g,gold,0,.251,0,.128,.127,.003);
    } else {
        cylinder(g,finish(0xb58165),0,.097,0,.084,.052,.194);
        cylinder(g,gold,0,.18,0,.086,.084,.009);
    }
    for(let i=0;i<count;i++) {
        const a=i*2.4, r=.14*Math.sqrt(i/count), h=.39-r*.62;
        const x=r*Math.cos(a), z=r*Math.sin(a);
        const stem=cylinder(g,leaf,x/2,.12+(h-.12)/2,z/2,.003,.003,Math.hypot(r,h-.12));
        stem.quaternion.setFromUnitVectors(new T.Vector3(0,1,0),new T.Vector3(x,h-.12,z).normalize());
        const petal=finish(i%4 || bouquet ? color : 0xf1ad99);
        const blade=round(g,leaf,x*1.08,h-.055,z*1.08,.029,.061,.008);
        blade.rotation.y=-a;
        blade.rotation.z=-.81;
        if(bouquet) {
            const bloom=rose(g,.046,false);
            bloom.position.set(x,h,z);
            bloom.quaternion.setFromUnitVectors(new T.Vector3(0,1,0),new T.Vector3(x,.097,z+.036).normalize());
            continue;
        }
        for(let j=0;j<5;j++) {
            const b=j*1.257;
            const part=round(g,petal,x+.022*Math.cos(b),h,z+.022*Math.sin(b),.029,.026,.014);
            part.rotation.order="YXZ";
            part.rotation.set(-.92,Math.PI/2-b,0);
        }
        round(g,finish(0x982244),x,h+.01,z,.018,.023,.018);
    }
    return g;
}

function foot(shoe, animated=false) {
    const skin=finish(0xd8a080);
    if (!animated) cylinder(shoe,skin,-.092,.179,0,.033,.029,.144);
    round(shoe,skin,-.08,.109,0,.044,.024,.029);
    round(shoe,skin,-.012,.075,0,.103,.022,.031).rotation.z=-.49;
}

export function product(kind,description="") {
    const g = new T.Group();
    if (kind === "heels") {
        for(const z of [-.064,.064]) {
            const shoe=pump();
            shoe.position.set(z*.38,0,z);
            shoe.rotation.y=z;
            g.add(shoe);
        }
    } else if (kind === "trainers") {
        for(const z of [-.067,.067]) {
            const shoe=new T.Group();
            shoe.position.z=z;
            g.add(shoe);
            round(shoe,cream,0,.022,0,.146,.022,.053);
            round(shoe,finish(0x948f88),0,.051,0,.139,.04,.05);
            round(shoe,finish(0x948f88),-.086,.074,0,.056,.046,.05);
            for (let i=0;i<5;i++) box(shoe,cream,-.036+i*.017,.09,0,.006,.004,.06);
        }
    } else if (kind === "cake") {
        cylinder(g,gold,0,.018,0,.245,.224,.036);
        for(let j=0;j<3;j++) {
            const r=.2-j*.053, y=.036+j*.133;
            cylinder(g,cream,0,y+.067,0,r,r,.134);
            cylinder(g,gold,0,y+.013,0,r+.001,r+.001,.009);
            for(let i=0;i<28;i++) {
                const a=i*Math.PI/14;
                round(g,pearl,r*Math.sin(a),y+.126,r*Math.cos(a),.008,.008,.008);
            }
            const count=[14,10,6][j];
            for(let i=0;i<count;i++) {
                const fraction=i/(count-1);
                const a=(fraction-.5)*2.48*(j===1?-1:1)+.17;
                const lift=.027+.078*fraction;
                const accent=j===1 && i===5 && /writing underneath|curls? upward/i.test(description);
                const bloom=rose(g,.021,true);
                const x=Math.sin(a), z=Math.cos(a);
                round(g,finish(0xc8cb9d),r*x,y+lift,r*z,.014,.014,.014);
                bloom.position.set((r+.009)*x,y+lift+(accent?.014:0),(r+.009)*z);
                bloom.rotation.order="YXZ";
                bloom.rotation.set(accent?.38:1.12,a,0);
                bloom.rotateY(i*2.2);
                if(accent) {
                    for(let k=0;k<6;k++)
                        box(g,dark,(r+.018)*x+(k-2.5)*.003,y+lift-.003,(r+.018)*z,
                            .001,.003+(k%3)*.001,.001).rotation.z=k*.22;
                }
            }
        }
    } else if (kind === "bread") {
        for(let j=-1;j<2;j++) {
            round(g,finish(0xc67732),0,.052,j*.105,.195,.053,.054);
            for(let i=-2;i<3;i++)
                round(g,finish(0xf1bc72),i*.055,.102-i*i*.002,j*.105,.012,.007,.034).rotation.y=.52;
        }
    } else if (kind === "bouquet") {
        const bouquet=flowers(0xb31535,12);
        cylinder(bouquet,finish(0x060505),0,.129,0,.096,.081,.044);
        return bouquet;
    } else if (kind === "book") {
        const cover=finish(0x801630);
        box(g,cream,0,.022,0,.184,.035,.255);
        for(const y of [.003,.041]) box(g,cover,0,y,0,.196,.006,.266);
        box(g,cover,-.095,.022,0,.012,.044,.266);
        for(const side of [-1,1]) {
            box(g,gold,side*.075,.045,0,.002,.001,.225);
            box(g,gold,0,.045,side*.112,.152,.001,.002);
        }
        add(g,new T.TorusGeometry(.026,.002,8,36),gold,0,.045,0).rotation.x=Math.PI/2;
    }
    return g;
}

// Macro inserts use a separate piece of tailoring so a full character never
// appears in an empty insert. The evidence is on the garment itself.
function tailoring(scene, data, paint) {
    const text = data.scene.actionSummary + " " + data.scene.visualDescription;
    const lapel = data.shot.detail === "lapel";
    const color = (/chestnut|brown|camel/i.test(text) ? 0x894627 :
        /ivory|cream|white|champagne/i.test(text) ? 0xf0dec0 :
        /black/i.test(text) ? 0x2b2a2a : 0x667488);
    const weave = paint(256,256,ctx => {
        ctx.fillStyle="#f1efeb";
        ctx.fillRect(0,0,256,256);
        for(let i=0;i<256;i+=4) {
            for(let j=0;j<256;j+=4) {
                ctx.fillStyle=(i+j)%8 ? "#aba39d" : "#c8bfba";
                ctx.fillRect(i,j,2,4);
                ctx.fillStyle="#fcf9f4";
                ctx.fillRect(i+2,j,2,2);
            }
        }
    });
    weave.wrapS=weave.wrapT=T.RepeatWrapping;
    weave.repeat.set(lapel ? 3 : 12,lapel ? 3 : 12);
    const wool=new T.MeshStandardMaterial({map:weave,color,bumpMap:weave,bumpScale:.001,roughness:.96});
    const fabric=new T.Group();
    scene.add(fabric);
    const [x,y,z]=data.set.table;
    function panel(coords,depth,mat) {
        const path=new T.Shape(coords.map(([u,v])=>new T.Vector2(u,v)));
        const geo=new T.ExtrudeGeometry(path,{depth:.006,bevelThickness:.002,bevelSize:.002,bevelSegments:3});
        return add(fabric,geo,mat,0,0,depth);
    }
    if(lapel) {
        fabric.position.set(x+.26,y+.59,z+.88);
        const knit=finish(/navy|blue/i.test(text) ? 0x192f4a : 0x403632);
        cylinder(fabric,knit,-.14,.36,-.177,.131,.162,.76);
        for(let i=0;i<54;i++)
            cylinder(fabric,knit,-.14,.115+i*.009,-.177,.161-i*.00037,.161-i*.00037,.004);
        panel([[-.64,-.63],[.03,-.63],[.029,.13],[-.10,.28],[-.51,.17]],.012,wool);
        panel([[-.32,.19],[-.125,.29],[.008,.13],[-.092,.069]],.045,wool);
        panel([[-.245,.085],[-.095,.055],[.042,.125],[.007,-.32]],.06,wool);
        if(/heel|shoe|pump/i.test(text)) {
            const stand=new T.Group();
            stand.position.set(fabric.position.x+.217,y+.51,fabric.position.z-.32);
            scene.add(stand);
            cylinder(stand,gold,0,-.243,0,.026,.067,.48);
            cylinder(stand,gold,0,-.012,0,.203,.203,.014);
            cylinder(stand,finish(0xbde2da,.23),0,0,0,.198,.198,.013);
            const display=pump();
            display.rotation.y=.35;
            stand.add(display);
        }
    } else {
        fabric.position.set(x+.89,y+.082,z+.18);
        fabric.rotation.x=-Math.PI/2;
        fabric.rotation.z=-.29;
        const sleeve=cylinder(fabric,wool,0,.128,-.073,.089,.073,.43);
        sleeve.scale.z=.91;
        panel([[-.076,-.073],[.079,-.073],[.068,.022],[-.065,.044]],.001,wool);
        panel([[-.074,-.068],[.075,-.068],[.068,-.041],[-.071,-.036]],.011,wool);
        for(let i=-13;i<=13;i++)
            box(fabric,cream,.005*i,-.053,.02,.003,.0009,.0007);
        if(/button/i.test(text)) round(fabric,pearl,-.027,.007,.016,.009,.009,.006);
        if(/clasp|snap|fastener/i.test(text)) {
            const silver=finish(0xc3cbd2,.19,.91);
            add(fabric,new T.TorusGeometry(.009,.0023,12,48),silver,.001,-.002,.015);
            round(fabric,silver,.001,-.002,.014,.006,.006,.003);
        }
        if(/stitch|thread|seam/i.test(text)) {
            const thread=finish(/blue/i.test(text)?0x1644b0:0xc2a984);
            for(let i=0;i<9;i++)
                round(fabric,thread,.016+.0038*i,-.018,.011,.00086,.004,.0011).rotation.z=i%2?.54:-.54;
        }
    }
    return fabric;
}

// A small second scene shows the physical evidence from the security camera.
// The merchandise stays put as the customer takes a half step away.
export function securityView(renderer, scene, data) {
    if(data.shot.screen!=="footwear") return null;
    const source=new T.Scene();
    source.environment=scene.environment;
    source.background=new T.Color(0x736359);
    source.add(new T.HemisphereLight(0xfffdfa,0xccaba1,1.3));
    const fill=new T.DirectionalLight(0xfff1de,2);
    fill.position.set(-1,2,2);
    source.add(fill);
    box(source,finish(0xae927b),0,-.262,0,2,.02,2);
    box(source,finish(0x673d34),0,-.075,0,.81,.07,.39);
    box(source,finish(0xb38278),0,-.021,0,.84,.042,.41);
    source.add(product("heels"));
    const text=data.scene.actionSummary+" "+data.scene.visualDescription;
    const shoes=/trainer|sneaker/i.test(text) ? product("trainers") : null;
    if(shoes) {
        shoes.position.set(.13,-.25,.515);
        shoes.rotation.y=1.6;
        source.add(shoes);
        for(const shoe of shoes.children) {
            // Continue the trousers past the edge of the security frame.
            const leg=cylinder(shoe,finish(0x516985),-.228,.313,0,.077,.049,.54);
            leg.rotation.z=.55;
            cylinder(shoe,finish(0x65819a),-.105,.111,0,.054,.054,.032).rotation.z=.55;
        }
    }
    const lens=new T.OrthographicCamera(-.49,.49,.49,-.49,.05,4);
    lens.position.set(.15,1.82,.81);
    lens.lookAt(0,-.08,.22);
    const target=new T.WebGLRenderTarget(384,384);
    return {map:target.texture, update(t) {
        // Keep one foot planted while the other lifts, turns and settles.
        if(shoes && /stand(s|ing)? back|steps? (away|back)|backs? away/i.test(text)) {
            const step=T.MathUtils.smoothstep(t,.12,.79);
            const foot=shoes.children[0];
            foot.position.x=-.103*step;
            foot.position.y=.045*Math.sin(step*Math.PI);
            foot.rotation.y=.23*step;
        }
        renderer.setRenderTarget(target);
        renderer.render(source,lens);
        renderer.setRenderTarget(null);
    }};
}

// Fingers curl behind the bezel. Only the thumb pads overlap the front edge.
function tabletGrip(group, side, skin) {
    const hand=new T.Group();
    group.add(hand);
    hand.position.set(.094*side,-.04,0);
    hand.scale.x=side;
    round(hand,skin,.011,-.014,-.011,.029,.052,.019).rotation.z=.26;
    for(let i=0;i<4;i++) {
        const length=[.054,.063,.058,.046][i];
        round(hand,skin,-.016,.022-.017*i,-.023,length*.57,.0085,.009).rotation.z=-.12;
    }
    round(hand,skin,.015,-.019,.005,.016,.034,.014).rotation.z=.42;
    round(hand,skin,.001,.004,.014,.0105,.026,.009).rotation.z=.43;
    round(hand,finish(0xbb7868,.38),-.004,.013,.0225,.0067,.009,.0018).rotation.z=.43;
    const wrist=cylinder(hand,skin,.037,-.081,-.015,.021,.028,.113);
    wrist.rotation.z=.37;
    const sleeve=cylinder(hand,finish(0x17263b),.071,-.164,-.016,.032,.046,.16);
    sleeve.rotation.z=.37;
}

function tablet(scene,data,paint,feed) {
    const group=new T.Group();
    const [x,y,z]=data.set.table;
    const text=data.scene.actionSummary+" "+data.scene.visualDescription;
    const held=data.shot.handheld;
    group.position.set(x+.8,y+(held?.38:.153),z+(held?.67:.24));
    group.rotation.x=-.31;
    scene.add(group);
    const body=finish(0x17181c,.28,.62);
    box(group,body,0,0,0,.18,.25,.012);
    if(held) {
        const skin=finish(data.shot.handTone || 0xd79c7c,.65);
        for(const side of [-1,1]) tabletGrip(group,side,skin);
    } else {
        box(group,body,0,-.034,-.061,.107,.008,.176).rotation.x=.86;
        if(/pedestal|brass|glass stand/i.test(text)) {
            cylinder(scene,gold,x+.8,y+.011,z+.24,.17,.17,.022);
            cylinder(scene,finish(0xbed6da,.21),x+.8,y+.027,z+.24,.169,.169,.009);
        }
    }
    round(group,finish(0x51677e),0,.119,.006,.002,.002,.001);
    const timecodes=data.shot.timecodes || [];
    const screen=paint(492,684,ctx=>{
        ctx.fillStyle="#101e2b";
        ctx.fillRect(0,0,492,684);
        const label=(title,x,y,size,color)=>{
            ctx.fillStyle=color;
            ctx.font="bold "+size+"px sans-serif";
            ctx.fillText(title,x,y,424);
        };
        if(feed) {
            label(/fitting/i.test(text)?"FITTING LOUNGE":"CAMERA",23,57,32,"#ffffff");
            ctx.fillStyle="#455465";
            ctx.fillRect(35,580,420,6);
            label("▶  PLAYBACK",30,652,28,"#81dacf");
        } else if(data.shot.screen==="records") {
            label(/incident/i.test(text)?"Incident reports":"Records",32,76,45,"#faf7f1");
            const author=text.match(/(?:submitted|filed) by ([\p{L}-]+)/iu)?.[1];
            if(author) label("Filed by "+author,34,136,35,"#80e4db");
            const count=Math.min(3,timecodes.length || 3);
            for(let i=0;i<count;i++) {
                const y=180+108*i;
                ctx.fillStyle="#2a3c4b";
                ctx.fillRect(30,y,432,92);
                ctx.strokeStyle="#8bbec6";ctx.lineWidth=4;
                ctx.strokeRect(56,y+22,40,49);
                for(const dy of [36,47,58]) ctx.fillRect(65,y+dy,21,3);
                label(timecodes[i] || "Report "+String(i+1).padStart(2,"0"),129,y+58,35,"#e5f5ff");
                label("›",402,y+59,42,"#a4ced5");
            }
            const month=text.match(/\b(January|February|March|April|May|June|July|August|September|October|November|December)\b/i)?.[1];
            if(/assessment/i.test(text)) {
                ctx.fillStyle="#ffcc78";
                ctx.fillRect(30,537,432,110);
                ctx.fillRect(30,524,152,16);
                label((month?month+" ":"")+(/\bHR\b/.test(text)?"HR":""),53,580,29,"#443529");
                label("Assessment",53,623,37,"#1b2432");
            }
        }
    });
    const display=new T.MeshBasicMaterial({map:screen});
    add(group,new T.PlaneGeometry(.164,.228),display,0,0,.0065);
    if(feed) {
        add(group,new T.PlaneGeometry(.164,.164),new T.MeshBasicMaterial({map:feed.map}),0,.006,.007);
        const progress=box(group,new T.MeshBasicMaterial({color:0x81dacf}),0,-.080,.007,.14,.002,.0004);
        const cursor=round(group,new T.MeshBasicMaterial({color:0xffffff}),0,-.080,.007,.003,.003,.001);
        const ctx=screen.image.getContext("2d");
        group.userData.animate=t=>{
            feed.update(t);
            const fraction=.12+.76*t;
            progress.scale.x=fraction;
            progress.position.x=-.07+.07*fraction;
            cursor.position.x=-.07+.14*fraction;
            const elapsed=t*data.durationSec;
            const pad=n=>String(Math.floor(n)).padStart(2,"0");
            ctx.fillStyle="#101e2b";
            ctx.fillRect(247,603,245,80);
            ctx.fillStyle="white";
            ctx.font="bold 33px monospace";
            ctx.fillText(timecodes[0] || pad(elapsed/60)+":"+pad(elapsed%60)+"."+pad(elapsed*100%100),273,652,203);
            screen.needsUpdate=true;
            if(held) group.rotation.z=.013*Math.sin(t*Math.PI*1.6);
        };
    } else if(/assessment/i.test(text)) {
        const highlight=box(group,new T.MeshBasicMaterial({color:0xff9f40}),-.07,-.083,.007,.002,.033,.0004);
        group.userData.animate=t=>{ highlight.scale.y=.35+.65*T.MathUtils.smoothstep(t,0,.4); };
    }
    return group;
}

// A shop wall can contain thousands of stationary meshes. Reuse identical
// geometry and finish within each wall to keep depth and shadow draws cheap.
function batchStock(wall) {
    wall.updateMatrixWorld(true);
    const inverse=wall.matrixWorld.clone().invert();
    const batches=new Map();
    wall.traverse(mesh=>{
        if(!mesh.isMesh) return;
        const {geometry,material}=mesh;
        const key=JSON.stringify([geometry.type,geometry.parameters || geometry.attributes.position.array,
            material.type,material.color.getHex(),material.roughness,material.metalness,material.side]);
        if(!batches.has(key)) batches.set(key,[]);
        batches.get(key).push(mesh);
    });
    for (const meshes of batches.values()) {
        if(meshes.length<2) continue;
        const first=meshes[0];
        const batch=new T.InstancedMesh(first.geometry,first.material,meshes.length);
        batch.castShadow=batch.receiveShadow=true;
        meshes.forEach((mesh,i)=>{
            batch.setMatrixAt(i,new T.Matrix4().multiplyMatrices(inverse,mesh.matrixWorld));
            mesh.removeFromParent();
        });
        wall.add(batch);
    }
}

// Only print words supplied for this shot. Keep the clue attached to its object.
function inscription(prop,kind,text,paint) {
    const clean=value=>value?.trim().replace(/^["“'‘]|["”'’]$/g,"");
    if(kind==="bouquet") {
        const card=clean(text.match(/(?:card|plaque)\s+(?:reads?|reading|says?)\s+([^,;\n]+?)(?:,|;|(?<!\bmr|\bms|\bmrs|\bdr)\.(?:\s|$)|$)/i)?.[1]);
        const note=clean(text.match(/dedication[^,.]{0,40}?(?:reads?|reading|says?)\s+([^.!?\n]+)/i)?.[1]);
        if(!card && !note)return;
        const surface=paint(880,400,ctx=>{
            ctx.fillStyle="#fff6df";ctx.fillRect(0,0,880,400);
            ctx.strokeStyle="#9f773e";ctx.lineWidth=7;ctx.strokeRect(17,17,846,366);
            ctx.textAlign="center";ctx.fillStyle="#371c1b";ctx.font="bold 72px Georgia";
            if(card)ctx.fillText(card,440,note?158:224,800);
            ctx.font="italic 76px Georgia";
            if(note)ctx.fillText(note,440,291,800);
        });
        const tag=add(prop,new T.PlaneGeometry(.246,.112),new T.MeshStandardMaterial({map:surface}),0,.157,.14);
        tag.rotation.x=-.26;
        tag.rotation.z=.057;
    }
    if(kind==="book") {
        const title=clean(text.match(/(?:embossed |cover )?title(?:d| reads)?\s+([^.!?\n]+)/i)?.[1]);
        const bird=/\b(bird|sparrow|wing|swallow)\b/i.test(text);
        if(!title && !bird) return;
        const print=paint(550,750,ctx=>{
            ctx.fillStyle="#ffde8c";
            if(bird) {
                ctx.beginPath();
                ctx.moveTo(143,123);ctx.quadraticCurveTo(226,100,271,169);
                ctx.quadraticCurveTo(337,90,402,93);
                ctx.quadraticCurveTo(350,118,309,179);
                ctx.lineTo(327,188);ctx.lineTo(301,196);ctx.lineTo(248,246);
                ctx.lineTo(259,208);ctx.lineTo(218,233);ctx.lineTo(252,183);
                ctx.quadraticCurveTo(211,124,143,123);ctx.fill();
            }
            if(title) {
                ctx.textAlign="center";ctx.font="bold 79px Georgia";
                const words=title.split(/\s+/);
                if(words.length>1) {
                    const split=Math.ceil(words.length/2);
                    ctx.fillText(words.slice(0,split).join(" "),275,555,465);
                    ctx.fillText(words.slice(split).join(" "),275,646,465);
                } else ctx.fillText(title,275,593,455);
            }
        });
        const plate=add(prop,new T.PlaneGeometry(.157,.217),new T.MeshBasicMaterial({map:print,transparent:true}),0,.0445,0);
        plate.rotation.x=-Math.PI/2;
        if(/manuscript|pages/i.test(text)) {
            const papers=box(prop,finish(0xfaf8f5),-.145,-.003,.009,.194,.006,.264);
            papers.rotation.y=.18;
            for(let i=0;i<16;i++)
                box(papers,finish(0x887974),0,.0036,i*.012-.098,.141,.0004,.0016);
        }
    }
}

// The planner only supplies bounded geometry. No external files, shaders or code.
function buildModel(rows, paint, subject) {
    if (!Array.isArray(rows) || !rows.length || rows.length>32) return null;
    const group=new T.Group();
    const flexible=/\b(?:hose|cable|cord|flexible tube)\b/i.test(subject);
    for (const row of rows) {
        if (!Array.isArray(row) || row.length<8 || !row.slice(1,7).every(n=>Number.isFinite(n) && Math.abs(n)<=150)) return null;
        const [kind,x,y,z,w,h,d,color,copy,angle]=row;
        if (Math.min(w,h,d)<=0 || typeof color!=="string" || !/^#[0-9a-f]{6}$/i.test(color)) return null;
        const mat=finish(color);
        let mesh;
        if (kind==="box") mesh=box(group,mat,x,y,z,w,h,d);
        else if (kind==="cylinder") {
            mesh=cylinder(group,mat,x,y,z,w/2,w/2,h);
            mesh.scale.z=d/w;
        } else if (kind==="oval") mesh=round(group,mat,x,y,z,w/2,h/2,d/2);
        else if (kind==="ring") {
            mesh=add(group,new T.TorusGeometry(.41,.09,10,40),mat,x,y,z);
            mesh.scale.set(w,h,d/.18);
        } else return null;
        if (Number.isFinite(angle)) mesh.rotation.z=T.MathUtils.degToRad(angle);
        if (kind!=="box" || typeof copy!=="string" || !copy.trim()) continue;
        const aspect=T.MathUtils.clamp(w/h,.125,8);
        const map=paint(Math.round(768*Math.min(1,aspect)),Math.round(768/Math.max(1,aspect)),ctx=>{
            const {width,height}=ctx.canvas;
            const lines=copy.slice(0,120).split(/\n/).slice(0,8);
            ctx.fillStyle=color;
            ctx.fillRect(0,0,width,height);
            const c=mat.color;
            ctx.fillStyle=c.r*.213+c.g*.715+c.b*.072>.26?"#101923":"#fffaf2";
            ctx.textAlign="center";
            ctx.textBaseline="middle";
            if (/handwritten|hand.written|in (?:blue|black) ink/i.test(subject) && ctx.fillStyle==="#101923") {
                ctx.translate(width/2,height/2);
                ctx.scale(width/768,width/768);
                const step=height*768/width/lines.length;
                lines.forEach((s,i)=>writeNote(ctx,s,(i-(lines.length-1)/2)*step+.09*step,step*.86));
                return;
            }
            ctx.font="bold 100px sans-serif";
            const size=Math.min(.76*height/lines.length,92*width/Math.max(1,...lines.map(s=>ctx.measureText(s).width)));
            ctx.font="bold "+size+"px sans-serif";
            lines.forEach((s,i)=>ctx.fillText(s,width/2,height/2+(i-(lines.length-1)/2)*size*1.14));
        });
        const front=new T.MeshStandardMaterial({map,roughness:.72});
        mesh.material=[mat,mat,mat,mat,front,mat];
    }
    if (flexible) {
        // Keep fittings and inscriptions rigid. Sweep a flexible tube away
        // from the centre with perpendicular end faces and crimped collars.
        const hose=group.children.find(part=>{
            const p=part.geometry.parameters;
            return part.geometry.type==="CylinderGeometry" && p.height>2*p.radiusTop*2
                && p.height>60 && Math.abs(part.rotation.z)<.1;
        });
        if (hose) {
            const {height,radiusTop:r}=hose.geometry.parameters;
            for (const part of [...group.children]) {
                if (part.geometry.parameters.height>.8*height) group.remove(part);
            }
            const origin=hose.position;
            const path=new T.CatmullRomCurve3([
                [-.34,-.53],[-.12,-.36],[0,-.17],[0,.17],[.12,.36],[.34,.53]
            ].map(([x,y])=>new T.Vector3(x*height,y*height,0).add(origin)));
            const radius=Math.min(r,height*.109);
            add(group,new T.TubeGeometry(path,64,radius,32,false),finish(0x28282a,.64),0,0,0);
            for (const end of [0,1]) {
                const axis=path.getTangentAt(end);
                const base=path.getPointAt(end);
                const steel=finish(0x9ca5ae,.31,.72);
                for(const [offset,len,width,material] of [[-.52,1.05,1.13,steel],[-.28,.13,1.15,dark],
                    [-.79,.12,1.15,dark],[.39,.8,.67,steel],[.81,.06,.47,dark]]) {
                    const ferrule=cylinder(group,material,0,0,0,radius*width,radius*width,len*radius);
                    ferrule.position.copy(base).addScaledVector(axis,(end?1:-1)*offset*radius);
                    ferrule.quaternion.setFromUnitVectors(new T.Vector3(0,1,0),axis);
                }
            }
            if (/\b(?:slit|gash|puncture|split|tear)\b/i.test(subject)) {
                // A broad cap can completely conceal a damaged contact point.
                // Keep the cut exposed and seat the smaller stem in the tear.
                const gap=new T.Group();
                gap.position.copy(origin);
                gap.position.z+=radius+.1;
                gap.rotation.z=-.42;
                group.add(gap);
                const lip=finish(0x585559,.84);
                for(const sign of [-1,1]) {
                    const edge=round(gap,lip,sign*radius*.31,0,0,radius*.14,radius*1.52,radius*.13);
                    edge.rotation.z=sign*.06;
                }
                round(gap,finish(0x060607),0,0,.7,radius*.32,radius*1.51,radius*.16);
                const cap=group.children.find(part=>Array.isArray(part.material) &&
                    part.geometry.parameters.width>radius && part.position.distanceTo(gap.position)<radius*1.6);
                if (cap && /embedded|lodged|caught|stuck/i.test(subject)) {
                    const centre=cap.position.clone();
                    const side=centre.x<origin.x?-1:1;
                    const shift=new T.Vector3(side*radius*1.63,-radius*.82,radius*.6);
                    for (const part of group.children) {
                        if (part===gap || part.position.distanceTo(centre)>.72*radius) continue;
                        if (part===cap || part.geometry?.type==="SphereGeometry" || part.geometry?.type==="TorusGeometry")
                            part.position.add(shift);
                    }
                    const end=cap.position.clone().add(new T.Vector3(-side*radius*.65,radius*.08,-radius*.36));
                    const start=gap.position.clone().add(new T.Vector3(0,0,radius*.31));
                    const axis=end.clone().sub(start);
                    const alloy=finish(cap.material[0].color.getHex(),.3,.55);
                    const broken=/\b(?:snapped|broken|severed|fractured)\b/i.test(subject);
                    for (const [t,length] of broken ? [[.22,.44],[.8,.51]] : [[.5,1]]) {
                        const shank=cylinder(group,alloy,0,0,0,.18*radius,.18*radius,length*axis.length());
                        shank.position.copy(start).addScaledVector(axis,t);
                        if(t<.5)shank.position.y+=radius*.27;
                        shank.quaternion.setFromUnitVectors(new T.Vector3(0,1,0),axis.clone().normalize());
                    }
                }
            }
        }
    }
    const bounds=new T.Box3().setFromObject(group);
    const size=bounds.getSize(new T.Vector3());
    group.position.sub(bounds.getCenter(new T.Vector3()));
    const model=new T.Group();
    model.add(group);
    return {model,size};
}

// Weave a label into a continuous rippled surface with stitched edges.
function fabricInsert(scene, data, paint) {
    const text=data.scene.actionSummary+" "+data.scene.visualDescription;
    if (!/woven tape|fabric label|sewn (?:on|inside|into)|embroidered label|stitched label/i.test(text)) return null;
    const caption=text.match(/["“]([^"”]{1,95})["”]/)?.[1];
    if (!caption) return null;
    const group=new T.Group();
    const [x,y,z]=data.set.table;
    group.position.set(x+.86,y+.154,z+.1);
    const map=paint(1536,1024,ctx=>{
        ctx.fillStyle=/ivory|white gown|wedding/i.test(text)?"#e1d7c6":"#692342";
        ctx.fillRect(0,0,1536,1024);
        ctx.fillStyle="rgba(0,0,0,.24)";
        ctx.fillRect(0,732,1536,10);
        ctx.fillStyle="#eadcc0";
        ctx.fillRect(180,422,1176,242);
        ctx.strokeStyle="#916c51";
        ctx.lineWidth=4;
        ctx.setLineDash([12,6]);
        ctx.strokeRect(194,436,1148,214);
        ctx.beginPath();
        ctx.moveTo(0,712);
        ctx.lineTo(1536,712);
        ctx.stroke();
        ctx.font="bold 80px serif";
        ctx.fillStyle="#342131";
        ctx.textAlign="center";
        ctx.fillText(caption,768,569,1084);
        ctx.fillStyle="rgba(0,0,0,.13)";
        for(let i=0;i<1536;i+=5) ctx.fillRect(i,0,1,1024);
        for(let j=0;j<1024;j+=5) ctx.fillRect(0,j,1536,1);
    });
    const fabric=new T.PlaneGeometry(.46,.31,160,40);
    const pos=fabric.attributes.position;
    for(let i=0;i<pos.count;i++) {
        const u=pos.getX(i),v=pos.getY(i);
        const fold=Math.sin(92*u+v)*(.003+.014*T.MathUtils.smoothstep(Math.abs(v),.03,.15));
        pos.setZ(i,fold+.008*Math.cos(23*u)+.003*Math.sin(30*v));
        pos.setY(i,v+.005*Math.cos(31*u));
    }
    fabric.computeVertexNormals();
    add(group,fabric,new T.MeshStandardMaterial({map,roughness:.96,bumpMap:map,bumpScale:.0018,side:T.DoubleSide}),0,0,0);
    group.userData.distance=1.27;
    scene.add(group);
    return group;
}

// Single pen strokes in a 6 x 9 cell. Keep a font fallback for other alphabets.
function writeNote(ctx, line, y, lineHeight) {
    const glyph={
        A:"M0 9L3 0L6 9M1 6L5 5", B:"M0 9L0 0L2 0C7 0 6 4 1 4L0 4C8 3 8 9 2 9L0 9",
        C:"M6 1C-1 -3 -2 13 6 8", D:"M1 9L1 0Q6 1 6 4Q6 8 1 9", E:"M6 0L1 1L0 9L6 8M1 5L4 4",
        F:"M1 9L1 0L6 0M0 5L5 4", G:"M6 1C1 -3 -2 9 2 9Q6 9 6 5L3 6", H:"M1 0L0 9M6 0L5 9M0 5L6 4",
        I:"M1 0L5 0M3 0L2 9M0 9L5 9", J:"M2 0L6 0M5 0L5 7Q3 11 0 7", K:"M1 0L0 9M6 0L1 5L6 9",
        L:"M1 0L0 9L6 8", M:"M0 9L1 0L3 6L6 0L6 9", N:"M0 9L1 0L6 9L6 0", O:"M4 0C-1 -1 -2 10 3 9C7 8 7 0 4 0",
        P:"M1 9L1 0C7 -2 8 5 1 5", Q:"M4 0C-1 -1 -2 10 3 9C7 8 7 0 4 0M3 6L6 10", R:"M1 9L1 0C7 -1 7 5 1 5L6 9",
        S:"M6 1C2 -2 -1 3 2 4C10 7 3 11 0 8", T:"M0 1L6 0M3 1L3 9", U:"M0 0C0 13 6 11 6 0", V:"M0 0L2 9L6 0",
        W:"M0 0L1 9L3 4L5 9L6 0", X:"M0 0L6 9M6 0L0 9", Y:"M0 0L3 5L6 0M3 5L2 9", Z:"M0 1L6 0L0 9L6 8",
        0:"M3 0C-1 0 -1 10 3 9C7 9 7 0 3 0",1:"M0 3L4 0L3 9",2:"M0 3C3 -5 10 1 0 9L6 8",
        3:"M0 1Q9 -1 2 4C8 3 7 11 0 8",4:"M4 0L0 6L6 6M5 2L5 9",5:"M6 0L1 1L1 4C7 1 8 10 0 9",
        6:"M6 0C0 0 -2 10 3 9C8 9 6 2 1 5",7:"M0 1L6 0L2 9M2 5L6 4",8:"M3 4C-3 1 7 -3 5 2C4 5 -4 9 3 9C9 9 5 5 3 4",
        9:"M5 4C0 8 -2 0 4 0Q7 0 3 9", "$":"M6 1C2 -2 -1 3 2 4C10 7 3 11 0 8M4 -1L2 10", "—":"M0 5L6 4", "-":"M1 5L5 4"
    };
    const chars=[...line];
    const scale=Math.min(630/(8*chars.length),lineHeight/12);
    ctx.strokeStyle=ctx.fillStyle="#1d3478";
    ctx.lineJoin=ctx.lineCap="round";
    chars.forEach((c,j)=>{
        if(c===" ")return;
        ctx.save();
        ctx.translate((j-chars.length/2)*scale*8,y+scale*(.64*Math.sin(j*8)-6));
        ctx.rotate(.087*Math.sin(j*5));
        ctx.transform(scale,0,-.17*scale,scale,0,0);
        ctx.lineWidth=.62+.07*Math.cos(j*7);
        if(glyph[c])ctx.stroke(new Path2D(glyph[c]));
        else {
            ctx.font="italic 10px serif";
            ctx.fillText(c,3,9);
        }
        ctx.restore();
    });
}

function paperInsert(scene, data, paint) {
    const text=data.scene.actionSummary+" "+data.scene.visualDescription;
    const caption=text.match(/["“]([^"”]{1,95})["”]/)?.[1];
    if (!caption || !/receipt|ticket|voucher|invoice|bill of sale/i.test(text) || /printer|roller/i.test(text)) return null;
    const ticket=/ticket/i.test(text), stamp=/stamp/i.test(text), sleeve=/sleeve|envelope/i.test(text);
    const handwriting=/handwritten|hand.written|in (?:blue|black) ink/i.test(text);
    const drawer=/\b(?:till|cash drawer|cash register)\b/i.test(text);
    const group=new T.Group();
    const [x,y,z]=data.set.table;
    group.position.set(x+.85,y+.16,z+.03);
    const map=paint(768,1024,ctx=>{
        ctx.fillStyle=/pink/i.test(text)?"#f2b3bf":ticket?"#e8e2ce":"#fff7e2";
        ctx.fillRect(0,0,768,1024);
        ctx.fillStyle=ticket?"#1b4754":"#5a5865";
        ctx.fillRect(0,0,768,18);
        ctx.font="bold 44px monospace";
        ctx.textAlign="center";
        ctx.fillText(ticket?"TICKET":/voucher/i.test(text)?"VOUCHER":/invoice/i.test(text)?"INVOICE":"RECEIPT",384,90);
        for(let i=40;i<735;i+=20) ctx.fillRect(i,118,12,4);
        ctx.font=handwriting?"italic bold 93px serif":"bold 59px monospace";
        const lines=[];
        let line="";
        for(const word of caption.split(/\s+/)) {
            if(line && ctx.measureText(line+" "+word).width>624) {
                lines.push(line);
                line="";
            }
            line+=(line?" ":"")+word;
        }
        lines.push(line);
        ctx.save();
        ctx.translate(384,handwriting?370:305);
        if(stamp) {
            ctx.rotate(-.083);
            ctx.fillStyle=ctx.strokeStyle=/purple/i.test(text)?"#642782":"#a3272e";
            ctx.lineWidth=7;
            ctx.strokeRect(-345,-135,690,270);
        }
        if (handwriting) {
            ctx.rotate(-.05);
            ctx.fillStyle="#203675";
        }
        lines.forEach((s,i)=>{
            const y=20+Math.min(74,203/lines.length)*(i-(lines.length-1)/2);
            if (!handwriting) return ctx.fillText(s,0,y,635);
            writeNote(ctx,s,y,Math.min(96,230/lines.length));
        });
        ctx.restore();
        if(!handwriting) for(let i=72;i<695;i+=7) ctx.fillRect(i,504,1+(i*19%5),74);
        ctx.fillStyle="rgba(162,132,88,.19)";
        for(let i=0;i<60;i++)ctx.fillRect(0,i*17,768,1);
    });
    const face=new T.PlaneGeometry(.236,.317,96,24);
    const pos=face.attributes.position;
    for(let i=0;i<pos.count;i++) {
        const u=pos.getX(i),v=pos.getY(i);
        pos.setZ(i,.004*Math.cos(21*u)+.003*Math.sin(52*v));
        if(v>.157 || v<-.157)pos.setY(i,v+.002*(i%2));
    }
    face.computeVertexNormals();
    add(group,face,new T.MeshStandardMaterial({map,roughness:.92,side:T.DoubleSide}),0,0,0);
    if (sleeve) {
        const leather=finish(0x653422);
        box(group,leather,0,-.093,-.012,.272,.128,.012);
        box(group,leather,0,-.11,.013,.272,.097,.012);
        for(const side of [-1,1]) for(let i=0;i<10;i++)
            box(group,cream,.128*side,-.07-i*.009,.019,.0015,.005,.0015);
        const ring=add(group,new T.TorusGeometry(.026,.004,12,36),gold,-.055,-.102,.023);
        box(group,gold,ring.position.x+.063,-.102,.023,.088,.012,.007);
        for(const dx of [0,.013]) box(group,gold,.045-dx,-.095,.023,.007,.024,.007);
    }
    group.rotation.z=.034;
    group.userData.distance=1.02;
    if (drawer) {
        // Lay the voucher in the open drawer. Its entire tray and camera share this basis.
        group.rotation.x=-Math.PI/2;
        group.position.set(x+.76,y+.068,z+.05);
        group.userData.overhead=true;
        const iron=finish(0x282e37,.36,.25);
        const nickel=finish(0xb9b9b6,.28,.55);
        box(group,iron,0,0,-.061,.45,.57,.014);
        box(group,iron,0,.389,.04,.47,.246,.21);
        box(group,iron,0,-.291,-.014,.465,.025,.095);
        box(group,nickel,0,-.309,.009,.21,.019,.016);
        for (const sign of [-1,1]) {
            for(const dx of [.13,.218]) box(group,iron,dx*sign,0,-.014,.011,.57,.095);
            for(let i=0;i<5;i++) {
                box(group,iron,.172*sign,.28-i*.112,-.023,.081,.008,.075);
                for(let j=0;j<4;j++) {
                    const coin=cylinder(group,(i+j)%2?gold:nickel,.174*sign+.009*Math.sin(j),.228-.11*i,
                                        -.046+j*.013,.029,.029,.012);
                    coin.rotation.x=Math.PI/2;
                }
            }
        }
        for(const sign of [-1,1]) {
            const b=.216*sign;
            box(group,iron,0,b,-.037,.246,.099,.009);
            for(let j=0;j<4;j++)box(group,finish(0xc9d2a4),.004*j,b,-.028+.003*j,.192,.088,.002);
            box(group,nickel,0,b,.005,.018,.08,.019);
        }
        box(group,iron,0,0,-.016,.246,.34,.016);
        group.userData.distance=1.42;
    }
    scene.add(group);
    return group;
}

// A lifted layer reveals an inscription on the substrate. Use a continuous
// curved surface so the underside and its shadow remain coherent in motion.
function peelingInsert(scene, data, paint) {
    const text=data.scene.actionSummary+" "+data.scene.visualDescription;
    if (!/peel|raised corner|lifted edge|curling (?:corner|edge)/i.test(text)
        || !/paint|canvas|wallpaper/i.test(text)) return null;
    const caption=text.match(/["“]([^"”]{1,30})["”]/)?.[1];
    if (!caption) return null;
    const group=new T.Group();
    const [x,y,z]=data.set.table;
    group.position.set(x+.82,y+.177,z);
    const weave=paint(1024,1024,ctx=>{
        ctx.fillStyle="#dfc99e";
        ctx.fillRect(0,0,1024,1024);
        for(let i=0;i<1024;i+=12) {
            ctx.fillStyle="#bb9e7b";
            ctx.fillRect(0,i,1024,4);
            ctx.fillStyle="#fff0d6";
            ctx.fillRect(i,0,3,1024);
        }
        ctx.fillStyle="#222932";
        ctx.font="bold 103px serif";
        ctx.fillText(caption,682,132,309);
    });
    box(group,new T.MeshStandardMaterial({map:weave,bumpMap:weave,bumpScale:.0018}),0,0,0,.35,.35,.012);
    const sheet=new T.PlaneGeometry(.35,.35,96,96);
    const pos=sheet.attributes.position;
    for(let i=0;i<pos.count;i++) {
        const u=pos.getX(i),v=pos.getY(i);
        const t=Math.max(0,(u+v-.113)/Math.SQRT2);
        const a=t/.052;
        const delta=(t-.052*Math.sin(a))/Math.SQRT2;
        pos.setXYZ(i,u-delta,v-delta,.007+.052*(1-Math.cos(a))+.00036*Math.sin(470*u));
    }
    sheet.computeVertexNormals();
    const tone=/blue/i.test(text)?0x164475:/red/i.test(text)?0x962934:/green/i.test(text)?0x245d52:0xbca16c;
    add(group,sheet,new T.MeshStandardMaterial({color:tone,side:T.DoubleSide,roughness:.43}),0,0,0);
    group.userData.distance=1.28;
    scene.add(group);
    return group;
}

function placeModel(scene, rows, paint, set, insert, subject="") {
    const asset=buildModel(rows,paint,subject);
    if (!asset) return null;
    const {model,size}=asset;
    const scale=insert ? Math.min(.38/size.x,.52/size.y,.29/size.z) : Math.min(2.35/size.x,2.1/size.y,.55/size.z);
    model.scale.setScalar(scale);
    size.multiplyScalar(scale);
    if (insert) {
        const [x,y,z]=set.table;
        model.position.set(x+.89,y+size.y/2+.002,z+.05);
        model.userData.distance=Math.max(size.x*3.86,size.y*2.08,.44)+size.z/2;
    } else {
        model.position.set(0,Math.max(1.46,.78+size.y/2),-2.76+size.z/2);
    }
    scene.add(model);
    return model;
}

export function dressSet(scene, data, portrait, paint, feed) {
    const set=data.set, type=set.type;
    const signature={boutique:"heels",bakery:"cake",florist:"bouquet",library:"book"}[type];
    const detail=data.shot.detail;
    const [x,y,z]=set.table;
    const collection=[0x771837,0x1c151b,0xcd875d,0xcdaf71,0x235444,0xaa2d28];
    const light=new T.MeshBasicMaterial({color:0xffe6bb});
    const trim=finish(set.wood);
    if (set.fixture) placeModel(scene,set.fixture,paint,set,false);
    if (detail==="custom" && !data.characters.length) {
        // A critique may target the material or placement supplied by a preset.
        // Let the redesigned geometry replace that preset on the second pass.
        const preset=!data.shot.redesigned && (fabricInsert(scene,data,paint) || paperInsert(scene,data,paint)
            || peelingInsert(scene,data,paint));
        return preset || placeModel(scene,data.shot.model,paint,set,true,data.scene.actionSummary);
    }
    if(signature) {
        for(const side of [0,-1,1]) {
            const wall=new T.Group();
            wall.position.set(3.35*side,0,side ? -.1 : -2.72);
            wall.rotation.y=-side*Math.PI/2;
            scene.add(wall);
            const count=side ? 2 : 3;
            for(let i=0;i<count;i++) {
                const cx=side ? (i-.5)*1.62 : -2.26+i*1.52;
                box(wall,trim,cx,1.53,0,1.51,2.77,.08);
                box(wall,finish(type==="library"?0x664334:0xd9c2a8),cx,1.58,.05,1.44,2.56,.04);
                for(const dx of [-.728,.728]) box(wall,gold,cx+dx,1.53,.1,.029,2.76,.18);
                for(let row=0;row<5;row++) {
                    const h=.36+row*.53;
                    box(wall,cream,cx,h,.212,1.46,.035,.37);
                    box(wall,gold,cx,h,.404,1.46,.019,.012);
                    box(wall,light,cx,h+.47,.183,1.38,.026,.04);
                    const n=type==="library"?17:3;
                    for(let j=0;j<n;j++) {
                        const px=cx+(j-(n-1)/2)*(1.36/n);
                        const color=collection[(j+row*2+i*3)%collection.length];
                        if(type==="library") {
                            const a=.27+.11*Math.abs(Math.sin(j*23+row*11));
                            box(wall,finish(color),px,h+.018+a/2,.23,.077,a,.294);
                            box(wall,gold,px,h+.095,.379,.066,.01,.003);
                        } else if(type==="boutique") {
                            const shoe=pump(color,false);
                            shoe.position.set(px,h+.019,.24);
                            shoe.scale.setScalar(1.19);
                            shoe.rotation.y=.23*(j-1);
                            wall.add(shoe);
                        } else if(type==="bakery") {
                            const loaf=product("bread");
                            loaf.position.set(px,h+.02,.23);
                            loaf.rotation.y=.15;
                            wall.add(loaf);
                        } else {
                            const bunch=flowers([0x9b1433,0xf2bc59,0xf3ddd8,0xcb6790][(i+j+row)%4],5);
                            bunch.position.set(px,h+.02,.23);
                            wall.add(bunch);
                        }
                    }
                }
            }
            batchStock(wall);
        }
    }
    if (detail==="tablet") return tablet(scene,data,paint,feed);
    if (detail==="lapel" || detail==="cuff") return tailoring(scene,data,paint);
    if (detail==="rope" || /velvet rope|stanchion/i.test((data.location.keyProps||[]).join(" "))) {
        const posts=[[-.28,-.73],[.22,.93]];
        for(const [x,z] of posts) {
            cylinder(scene,gold,x,.03,z,.128,.145,.05);
            cylinder(scene,gold,x,.5,z,.019,.023,.93);
            round(scene,gold,x,.982,z,.042,.042,.042);
        }
        if(!set.ropeOpen) {
            const path=new T.CatmullRomCurve3([
                new T.Vector3(-.28,.92,-.73),new T.Vector3(-.03,.72,.10),new T.Vector3(.22,.92,.93)
            ]);
            add(scene,new T.TubeGeometry(path,24,.029,12,false),finish(0x7d1432),0,0,0);
        }
        if(detail==="rope" && !data.characters.length) return {position:new T.Vector3(.18,.925,.84)};
    }
    if (detail==="terminal" && !data.characters.length) {
        const pos=new T.Group();
        const text=data.scene.actionSummary+" "+data.scene.visualDescription;
        const portable=!/receipt printer|thermal printer/i.test(text);
        pos.position.set(x+.77,y+.026,z+.21);
        const shell=finish(0x28272a);
        const onBench=/velvet bench/i.test(text);
        if(onBench) {
            box(pos,finish(0x9b6d6c),0,-.071,0,.62,.094,.46);
            if(/heel|pump/i.test(text)) {
                const shoe=pump();
                shoe.position.set(-.204,-.023,.002);
                shoe.rotation.y=.18;
                pos.add(shoe);
            }
        }
        const ink=finish(0x101217);
        const light=new T.MeshBasicMaterial({color:0x42dcb4});
        const slotY=portable?.026:.072;
        const slotZ=portable?-.081:-.003;
        if(portable) {
            box(pos,shell,0,0,0,.104,.049,.186);
            box(pos,light,0,.026,-.036,.084,.004,.046);
            for(let i=0;i<4;i++) for(let j=0;j<3;j++)
                box(pos,i===3?[finish(0xad2738),gold,finish(0x298e63)][j]:cream,(j-1)*.03,.028,.009+i*.021,.023,.008,.015);
        } else {
            box(pos,shell,0,.023,0,.126,.095,.134);
            box(pos,ink,0,.071,-.034,.122,.004,.06);
            box(pos,light,.041,.071,.044,.014,.003,.006);
        }
        box(pos,ink,0,slotY,slotZ,.09,.003,.008);
        const paper=paint(480,600,ctx=>{
            ctx.fillStyle="#fffcf6";
            ctx.fillRect(0,0,480,600);
            if(/unmarked|blank receipt/i.test(text)) return;
            // Keep every visible transaction fact traceable to this shot.
            const amount=text.match(/[£$€]\s?\d[\d,.]*/)?.[0].replace(/[,.]$/,"");
            const status=text.match(/\b(approved|declined|refunded|cancelled)\b/i)?.[0];
            const time=text.match(/\b(?:[01]?\d|2[0-3]):[0-5]\d(?:\s?[AP]M)?\b/i)?.[0];
            ctx.textAlign="center";
            ctx.fillStyle="#2a2828";
            ctx.font="bold 80px monospace";
            if(amount)ctx.fillText(amount,240,143,432);
            ctx.fillRect(29,183,422,4);
            ctx.font="bold 75px monospace";
            if(status)ctx.fillText(status.toUpperCase(),240,277,420);
            if(time)ctx.fillText(time,240,384,420);
            ctx.fillRect(29,432,422,4);
        });
        const slip=add(pos,new T.PlaneGeometry(.078,.103),
            new T.MeshStandardMaterial({map:paper,side:T.DoubleSide,roughness:.99}),0,0,0);
        const tilt=portable?.89:.72;
        slip.rotation.x=-tilt;
        pos.userData.animate=t=>{
            const f=.17+.83*T.MathUtils.smoothstep(t,0,.62);
            slip.scale.y=f;
            slip.position.set(0,slotY+.002+.0515*f*Math.cos(tilt),slotZ-.0515*f*Math.sin(tilt));
            paper.repeat.y=f;
            paper.offset.y=1-f;
            light.color.set(t<.12||t>.21 ? 0x47d7a2 : 0x13423d);
        };
        scene.add(pos);
        return pos;
    }
    // A framed render of the actual portrait-only cast member, on the back wall.
    if (portrait) {
        const frame=new T.Group();
        frame.position.set(.03,1.72,-2.16);
        box(frame,gold,0,0,0,1.08,1.44,.08);
        box(frame,cream,0,0,.05,1,1.36,.035);
        add(frame,new T.PlaneGeometry(.92,1.24),new T.MeshBasicMaterial({map:portrait}),0,0,.076);
        scene.add(frame);
        if(detail==="portrait" && !data.characters.length) return frame;
    }
    if (detail==="clock" || detail==="security_camera") {
        const mount=new T.Group();
        mount.position.set(set.doorX,2.77,-2.87);
        scene.add(mount);
        if (detail==="clock") {
            cylinder(mount,gold,0,0,0,.202,.202,.056).rotation.x=Math.PI/2;
            cylinder(mount,cream,0,0,.03,.19,.19,.01).rotation.x=Math.PI/2;
            for (let i=0;i<60;i++) {
                const a=i*Math.PI/30;
                box(mount,dark,.172*Math.sin(a),.172*Math.cos(a),.037,
                    i%5?.002:.006,i%5?.009:.024,.002).rotation.z=-a;
            }
            const minutes=data.shot.minutes ?? 610;
            function hand(angle,length,width,z) {
                box(mount,dark,Math.sin(angle)*length/2,Math.cos(angle)*length/2,z,
                    width,length,.004).rotation.z=-angle;
            }
            hand(minutes*Math.PI/360,.109,.011,.04);
            hand(minutes*Math.PI/30,.153,.007,.046);
            round(mount,gold,0,0,.054,.012,.012,.006);
        } else {
            const shell=finish(0x19191c);
            box(mount,shell,0,0,.013,.123,.123,.05);
            box(mount,shell,0,-.013,.129,.15,.129,.213);
            cylinder(mount,finish(0x41444a),0,-.014,.236,.056,.056,.04).rotation.x=Math.PI/2;
            round(mount,finish(0x091328,.1,.36),0,-.014,.257,.044,.044,.016);
            round(mount,new T.MeshBasicMaterial({color:0xff1000}),.061,.029,.237,.006,.006,.006);
        }
        if(!data.characters.length) return mount;
    }
    if (detail==="card" && !data.characters.length) {
        const card=new T.Group();
        const surface=paint(740,384,ctx=>{
            ctx.fillStyle="#fff6e2";ctx.fillRect(0,0,740,384);
            ctx.strokeStyle="#98632c";ctx.lineWidth=7;ctx.strokeRect(17,17,706,350);
            ctx.fillStyle="#482734";ctx.textAlign="center";ctx.font="italic 55px Georgia";
            ctx.fillText(data.shot.label||"Reservation",370,217,637);
        });
        add(card,new T.PlaneGeometry(.32,.166),new T.MeshStandardMaterial({map:surface}),0,0,.01);
        box(card,gold,0,0,0,.326,.172,.012);
        card.position.set(x+.8,y+.09,z+.12);
        scene.add(card);
        return card;
    }
    const kind=["heels","trainers","cake","bouquet","book","bread"].includes(detail) ? detail : signature;
    if(!kind || (data.shot.holder && data.characters.some(c=>c.id===data.shot.holder))) return null;
    const prop=product(kind,data.scene.actionSummary);
    inscription(prop,kind,data.scene.actionSummary || data.scene.visualDescription,paint);
    prop.position.set(x+.88,y+.005,z+.08);
    if ((type==="bakery" || type==="florist") && signature===kind) {
        // Put the signature item in the clear gap between the actors, above the counter.
        cylinder(scene,gold,x,y+.057,z+.31,.154,.194,.114);
        cylinder(scene,cream,x,y+.13,z+.31,.268,.268,.034);
        prop.position.set(x,y+.147,z+.31);
    }
    if(type==="boutique") {
        const velvet=finish(0x682b42);
        const bench=(set.furnishings||[]).find(p=>p.item==="bench");
        if(!data.characters.length && kind==="heels" && /floor.level|on .*carpet/i.test(data.scene.actionSummary)) {
            prop.position.set(0,.01,.3);
            if (/beneath .*jeans|under .*jeans/i.test(data.scene.actionSummary)) {
                for (const shoe of prop.children) {
                    foot(shoe);
                    cylinder(shoe,finish(0x567599),-.092,.55,0,.076,.056,.7);
                    cylinder(shoe,finish(0x6a89ad),-.092,.226,0,.059,.058,.054);
                }
            }
            scene.add(prop);
            return prop;
        }
        if(bench && /fitting|bench|velvet seat/i.test(data.location.name+" "+data.scene.actionSummary)) {
            prop.position.set(T.MathUtils.clamp(bench.x,-3.15,3.15),.532,bench.z+.045);
        }
        const {x:px,y:py,z:pz}=prop.position;
        box(scene,velvet,px,py+.02,pz,.47,.04,.336);
        box(scene,gold,px,py+.009,pz,.474,.006,.34);
        prop.position.y+=.04;
    }
    scene.add(prop);
    return detail===kind ? prop : null;
}

// Dress the original rig so facial identity and hand animation survive a change of clothes.
export function wardrobe(root, person, scene, data, paint) {
    const outfit=person.baseOutfit||"";
    const knit=/sweater|jumper|pullover|hoodie|knitwear|sweatshirt|smock/i.test(outfit);
    const apron=/apron/i.test(outfit);
    const smock=/smock/i.test(outfit);
    const skirt=/\bskirt\b/i.test(outfit);
    const uniform=/scrubs?|coveralls?|overalls?|jumpsuit|tracksuit/i.test(outfit);
    const formal=/\b(?:pantsuit|suit|formal|blazer|dinner jacket|tuxedo|tailored .*jacket)\b/i.test(outfit);
    const casual=knit || apron || uniform || (!formal &&
        /plain|simple|worn|work shirt|denim|jeans|casual|t-shirt|tee|sweatshirt|uniform|duty shirt|polo|tank top|sweatpants|workwear/i.test(outfit));
    const wear=root.getObjectByName("Outfit_formal") && formal ? "formal" : "original";
    const top=knit || /t-shirt|tee|scrubs?|tank top/i.test(outfit) ? "tee" : "shirt";
    const clothes=casual ? ["Skin_"+top,"Top_"+top,"Trousers","Shoes"] : ["Skin_"+wear,"Outfit_"+wear];
    const heels=casual && /wearing .*heels|in .*heels|pearl.*strap.*heel|heeled pumps/i.test(outfit);
    const colors=[[/rust|orange/i,0xc45a26],[/green/i,0x245748],[/cream|ivory/i,0xe9dbc2],
        [/grey|gray/i,0x98969a],[/navy/i,0x263552],[/white/i,0xf4eee2],[/black/i,0x242326],[/red/i,0xa92934]];
    const color=colors.find(([pattern])=>pattern.test(outfit.split(/sweater|jumper|shirt|hoodie|polo|apron|smock| and |,/i)[0]))?.[1] || person.primaryColorHex;
    const cloth=(denim)=>{
        const tex=paint(512,512,ctx=>{
            ctx.fillStyle="#f1ede9";
            ctx.fillRect(0,0,512,512);
            ctx.strokeStyle=denim?"#bac5ce":"#b9b5b4";
            ctx.lineWidth=denim?1.2:1.9;
            ctx.beginPath();
            for(let x=0;x<512;x+=8) for(let y=0;y<512;y+=8) {
                ctx.moveTo(x,y);
                ctx.lineTo(x+4,y+6);
                if (!denim) ctx.lineTo(x+8,y);
            }
            ctx.stroke();
            if (!denim && /paint[- ](?:stained|spattered|splattered|flecked)|paint (?:stains|splashes)/i.test(outfit)) {
                const palette=["#fff7ef","#aa0610","#007979","#422085"];
                for(let i=0;i<30;i++) {
                    const x=(i*167+61)%512, y=(i*263+31)%512;
                    ctx.fillStyle=palette[i%4];
                    for(let j=0;j<7;j++) {
                        ctx.beginPath();
                        ctx.ellipse(x+Math.cos(j*16)*j*4,y+Math.sin(j*23)*j*5,
                                    11/(1+j),22/(1+j),i*.71,0,Math.PI*2);
                        ctx.fill();
                    }
                }
            }
        });
        tex.wrapS=tex.wrapT=T.RepeatWrapping;
        tex.repeat.set(3,3);
        return new T.MeshStandardMaterial({map:tex,color:denim?0x6281a3:color,roughness:.98,bumpMap:tex,bumpScale:.0018});
    };
    root.traverse(obj=>{
        if(!obj.isMesh)return;
        obj.visible=["Hair","Body",...clothes].includes(obj.name) && !(heels && obj.name==="Shoes");
        obj.frustumCulled=false;
        obj.castShadow=obj.receiveShadow=obj.visible;
        if(!obj.visible)return;
        // Some rigs share a material between the jacket and hands.
        if (obj.name.startsWith("Outfit")) obj.material=obj.material.clone();
        const mat=obj.material;
        if(obj.name==="Hair") {
            mat.side=T.DoubleSide;
            mat.alphaTest=.38;
            mat.alphaToCoverage=true;
            mat.roughness=.78;
        }
        if(obj.name.startsWith("Outfit")) {
            if (formal && mat.map) {
                // Keep lapels, seams and shirt highlights from the original texture.
                const dye = new T.Color(person.primaryColorHex);
                if (skirt) hosiery(obj);
                mat.onBeforeCompile=shader=>{
                    shader.uniforms.fabricColor={value:dye};
                    shader.uniforms.skirt={value:skirt};
                    shader.vertexShader="varying float garmentY;\n"+shader.vertexShader.replace(
                        "#include <begin_vertex>", "#include <begin_vertex>\n garmentY = position.y;");
                    shader.fragmentShader="varying float garmentY; uniform bool skirt;\n"+shader.fragmentShader;
                    shader.fragmentShader="uniform vec3 fabricColor;\n"+shader.fragmentShader.replace(
                        "#include <map_fragment>", `#include <map_fragment>
                        float luma = dot(diffuseColor.rgb,vec3(.2126,.7152,.0722));
                        vec3 dyed = fabricColor * (.38 + 2.4 * sqrt(luma));
                        diffuseColor.rgb=mix(dyed,diffuseColor.rgb,smoothstep(.22,.64,luma));
                        if (skirt && garmentY<.65) diffuseColor.rgb=vec3(.035,.024,.022)*(.6+sqrt(luma));`);
                };
            } else mat.color.lerp(new T.Color(person.primaryColorHex),.44);
            if(data.portraitSession) obj.material=cream;
        }
        if(obj.name.startsWith("Top_")) {
            obj.material=cloth(false);
            if(apron) obj.material.color.set(0xece1cf);
            if(knit) {
                const pos=obj.geometry.attributes.position;
                for(let i=0;i<pos.count;i++) {
                    const loose=T.MathUtils.clamp((1.45-pos.getY(i))*3.8,0,1);
                    pos.setXYZ(i,pos.getX(i)*(1+.12*loose),pos.getY(i)-.065*loose,pos.getZ(i)*(1.04+.17*loose));
                }
                obj.geometry.computeVertexNormals();
            }
        }
        if (obj.name==="Trousers") {
            if (uniform) obj.material=cloth(false);
            const bottoms=outfit.match(/(?:black|grey|gray|navy|white|cream|green|rust|red|charcoal|khaki|beige)(?:[- ](?:work|track|dress|suit|cotton|slim|straight|leg|cargo)){0,3}[- ](?:pants|trousers|slacks|jeans)\b/i);
            if (bottoms) {
                obj.material=cloth(false);
                obj.material.color.set(colors.find(([pattern])=>pattern.test(bottoms[0]))?.[1]
                    || (/charcoal/i.test(bottoms[0])?0x343338:0xb8a17e));
            }
        }
        if(obj.name==="Trousers" && heels) {
            const bind=side=>{
                const bone=name=>obj.skeleton.bones.findIndex(b=>b.name==="mixamorig"+side+name);
                const ankle=new T.Vector3().setFromMatrixPosition(obj.skeleton.boneInverses[bone("Foot")].clone()
                    .invert().premultiply(obj.bindMatrix.clone().invert()));
                return {index:bone("Leg"),ankle};
            };
            const ends=[bind("Left"),bind("Right")];
            const pos=obj.geometry.attributes.position;
            for(let i=0;i<pos.count;i++) {
                const y=pos.getY(i);
                if (y<.38) {
                    // Cuffed jeans follow the shin. Leaving the original boot-cut weights
                    // here twists the hem around the ankle as the foot rolls.
                    const {index,ankle}=ends[pos.getX(i)>0?0:1];
                    if (index>=0) {
                        obj.geometry.attributes.skinIndex.setXYZW(i,index,0,0,0);
                        obj.geometry.attributes.skinWeight.setXYZW(i,1,0,0,0);
                    }
                    const t=T.MathUtils.smoothstep(.38-y,.02,.26);
                    const x=pos.getX(i),z=pos.getZ(i);
                    const a=Math.atan2((z+.036)*.7,x-Math.sign(x)*.122);
                    pos.setXYZ(i,T.MathUtils.lerp(x,ankle.x+.058*Math.cos(a),t),
                               .199+Math.max(0,y-.06)*.566,
                               T.MathUtils.lerp(z,ankle.z+.059*Math.sin(a),t));
                }
            }
            obj.geometry.computeVertexNormals();
        }
        if(obj.name==="Trousers" && /jeans|denim (?:pants|trousers)/i.test(outfit) && !/black jeans|white jeans/i.test(outfit)) {
            obj.material=cloth(true);
            if(/chalk|flour/i.test(outfit)) {
                const pos=obj.geometry.attributes.position, values=[];
                for(let i=0;i<pos.count;i++) {
                    const x=pos.getX(i), y=pos.getY(i);
                    const dust=y>.37 && y<.76 && Math.sin(x*103+y*66)>.84 ? .75:0;
                    values.push(1+dust,1+dust*.8,1+dust*.6);
                }
                obj.geometry.setAttribute("color",new T.Float32BufferAttribute(values,3));
                obj.material.vertexColors=true;
            }
        }
        if(obj.name==="Shoes" && /trainer|sneaker|canvas/i.test(outfit)) obj.material=finish(0xd8d5cf);
    });
    const sleeves=knit?["Left","Right"].map(side=>sleeve(scene,root,side,cloth(false))):[];
    if (apron) sleeves.push(apronPanel(scene,root,cloth(false)));
    if (skirt || smock) sleeves.push(skirtPanel(scene,root,cloth(false),smock));
    if (/denim jacket|jean jacket/i.test(outfit) && casual) {
        const torso=root.getObjectByName("Top_"+top);
        if (torso) denimJacket(torso, paint);
    }
    const feet=heels ? ["Left","Right"].map(side=>{
        const mesh=pump();
        foot(mesh,true);
        const leg=cylinder(scene,finish(0xd8a080),0,0,0,.032,.029,1);
        scene.add(mesh);
        const cuff=cylinder(scene,finish(0x6482a3),0,0,0,.068,.063,.071);
        return {mesh,leg,cuff,ankle:root.getObjectByName("mixamorig"+side+"Foot"),toe:root.getObjectByName("mixamorig"+side+"ToeBase")};
    }):[];
    const held=data.shot.holder===person.id ? product(data.shot.detail) : null;
    const tray=held && ["heels","trainers"].includes(data.shot.detail);
    if(tray) {
        box(held,dark,0,-.013,0,.39,.026,.267);
        box(held,gold,0,-.007,0,.392,.005,.269);
        for(const sign of [-1,1]) {
            cylinder(held,gold,.181*sign,.14,0,.005,.005,.28);
        }
        box(held,gold,0,.28,0,.376,.012,.014);
    }
    const grip=root.getObjectByName("mixamorigRightHandMiddle1") || root.getObjectByName("mixamorigRightHand");
    if(held)scene.add(held);
    return ()=>{
        for(const update of sleeves) update();
        for(const {mesh,leg,cuff,ankle,toe} of feet) {
            ankle.getWorldPosition(mesh.position);
            const axis=toe.getWorldPosition(new T.Vector3()).sub(mesh.position);
            mesh.position.y=Math.max(.012,mesh.position.y-.085);
            axis.y=0;
            mesh.position.addScaledVector(axis.normalize(),.092);
            mesh.rotation.y=-Math.atan2(axis.z,axis.x);
            const base=mesh.localToWorld(new T.Vector3(-.092,.108,0));
            const joint=ankle.getWorldPosition(new T.Vector3());
            const end=ankle.parent.getWorldPosition(new T.Vector3()).sub(joint)
                .normalize().multiplyScalar(.135).add(joint);
            cuff.position.copy(end);
            cuff.quaternion.setFromUnitVectors(new T.Vector3(0,1,0),end.clone().sub(joint).normalize());
            leg.position.lerpVectors(base,end,.5);
            leg.scale.y=end.distanceTo(base);
            leg.quaternion.setFromUnitVectors(new T.Vector3(0,1,0),end.sub(base).normalize());
        }
        if(held) {
            grip.getWorldPosition(held.position);
            held.position.y-=tray?.28:data.shot.detail==="bouquet"?.18:.14;
            held.rotation.y=root.rotation.y-(tray?Math.PI/2:0);
        }
    };
}

// Map seams, pockets and buttons in the garment's bind pose. They then follow
// the skinned mesh during walks and gestures, including in profile.
function denimJacket(mesh, paint) {
    const pos=mesh.geometry.attributes.position;
    const uv=mesh.geometry.attributes.uv;
    for(let i=0;i<pos.count;i++) {
        const x=pos.getX(i), y=pos.getY(i), z=pos.getZ(i);
        const torso=1-T.MathUtils.smoothstep(Math.abs(x),.16,.27);
        const loose=torso*(1-T.MathUtils.smoothstep(y,1.05,1.48));
        pos.setXYZ(i,x*(1+.14*loose),y-.065*loose,z*(1+.23*loose));
        uv.setXY(i,(x+.72)/1.44,(y-.9)/.72);
    }
    mesh.geometry.computeVertexNormals();
    const tex=paint(1536,768,ctx=>{
        ctx.fillStyle="#7294b5";
        ctx.fillRect(0,0,1536,768);
        ctx.strokeStyle="#91abc4";
        ctx.beginPath();
        for(let x=-768;x<1536;x+=3) {
            ctx.moveTo(x,0);
            ctx.lineTo(x+768,768);
        }
        ctx.stroke();
        const seam=(x,y,w,h)=>{
            ctx.fillStyle="#47698b";
            ctx.fillRect(x,y,w,h);
            ctx.strokeStyle="#c9ab7c";
            ctx.setLineDash([4,3]);
            ctx.lineWidth=2;
            ctx.strokeRect(x+3,y+3,w-6,h-6);
        };
        seam(0,223,1536,15);
        seam(0,625,1536,72);
        seam(752,0,32,716);
        for (const sign of [-1,1]) {
            const x=768+sign*99;
            seam(x-57,241,114,106);
            seam(x-61,242,122,36);
            seam(763+sign*163,220,10,406);
            seam(763+sign*478,0,12,620);
        }
        ctx.fillStyle="#d9b677";
        for(let y=143;y<695;y+=79) {
            ctx.beginPath();
            ctx.arc(768,y,8,0,2*Math.PI);
            ctx.fill();
        }
    });
    tex.flipY=true;
    mesh.material=new T.MeshStandardMaterial({map:tex,roughness:.89,bumpMap:tex,bumpScale:.001});
}

// Taper the original rig's lower garment to the leg bones under the skirt.
function hosiery(mesh) {
    const pos=mesh.geometry.attributes.position;
    const legs=["Left","Right"].map(side=>{
        const joint=key=>{
            const i=mesh.skeleton.bones.findIndex(b=>b.name==="mixamorig"+side+key);
            return new T.Vector3().setFromMatrixPosition(mesh.skeleton.boneInverses[i].clone()
                .invert().premultiply(mesh.bindMatrix.clone().invert()));
        };
        return [joint("Foot"),joint("Leg")];
    });
    for(let i=0;i<pos.count;i++) {
        const y=pos.getY(i);
        if(y<.115 || y>.68)continue;
        const x=pos.getX(i),z=pos.getZ(i);
        const [ankle,knee]=legs.find(([a])=>Math.sign(x)===Math.sign(a.x)) || legs[0];
        const centre=ankle.clone().lerp(knee,T.MathUtils.clamp((y-ankle.y)/(knee.y-ankle.y),0,1));
        const f=.55+.19*T.MathUtils.smoothstep(y,.16,.41)+.26*T.MathUtils.smoothstep(y,.48,.68);
        pos.setXYZ(i,centre.x+(x-centre.x)*f,y,centre.z+(z-centre.z)*f);
    }
    mesh.geometry.computeVertexNormals();
}

// A fitted skirt wraps both thighs. Follow both knees so the hem widens with a stride.
function skirtPanel(scene, root, material, smock) {
    const rings=smock ? [[-.43,.162,.13],[-.17,.202,.16],[0,.218,.173],[.39,.232,.183],[.4,.23,.18]]
                      : [[-.12,.195,.144],[0,.211,.157],[.25,.214,.16],[.73,.218,.16],[1.08,.226,.155],[1.10,.225,.153]];
    const count=41, points=new T.Float32BufferAttribute(new Float32Array(count*rings.length*3),3);
    const geometry=new T.BufferGeometry();
    const uv=[],idx=[];
    rings.forEach(([height],i)=>{
        for(let j=0;j<count;j++) {
            const a=i*count+j;
            uv.push(j/(count-1),height);
            if(i && j)idx.push(a-count-1,a-1,a,a,a-count,a-count-1);
        }
    });
    geometry.setAttribute("position",points);
    geometry.setAttribute("uv",new T.Float32BufferAttribute(uv,2));
    geometry.setIndex(idx);
    material.side=T.DoubleSide;
    const mesh=add(scene,geometry,material,0,0,0);
    mesh.frustumCulled=false;
    const world=name=>root.getObjectByName("mixamorig"+name).getWorldPosition(new T.Vector3());
    return ()=>{
        const L=world("LeftUpLeg"), R=world("RightUpLeg");
        const l=world("LeftLeg"), r=world("RightLeg");
        const down=l.clone().add(r).sub(L).sub(R).normalize();
        rings.forEach(([height,w,d],i)=>{
            const a=L.clone().lerp(l,height);
            const b=R.clone().lerp(r,height);
            const center=a.clone().lerp(b,.5);
            const right=a.clone().sub(b).normalize();
            const face=right.clone().cross(down).normalize();
            const width=w+Math.max(0,a.distanceTo(b)-.2)*.5;
            for(let j=0;j<count;j++) {
                const angle=2*Math.PI*j/(count-1);
                const p=center.clone().addScaledVector(right,width*Math.cos(angle))
                    .addScaledVector(face,d*Math.sin(angle));
                points.setXYZ(i*count+j,p.x,p.y,p.z);
            }
        });
        points.needsUpdate=true;
        geometry.computeVertexNormals();
    };
}

// A tied front panel follows the chest, hips and legs, including on a walk.
function apronPanel(scene, root, fabric) {
    const bone=name=>root.getObjectByName("mixamorig"+name);
    const hips=bone("Hips"), left=bone("LeftArm"), right=bone("RightArm");
    const rows=[[.91,.73,.147],[.72,.9,.172],[.35,1.3,.16],[.09,1.52,.17],[-.27,1.46,.18],[-.76,1.37,.19]];
    const count=21;
    const geometry=new T.BufferGeometry();
    const points=new T.Float32BufferAttribute(new Float32Array(rows.length*count*3),3);
    const uv=[],idx=[];
    rows.forEach(([height],i)=>{
        for(let j=0;j<count;j++) {
            const a=i*count+j;
            uv.push(j/(count-1),height);
            if(i && j)idx.push(a-count-1,a-1,a,a,a-count,a-count-1);
        }
    });
    geometry.setAttribute("position",points);
    geometry.setAttribute("uv",new T.Float32BufferAttribute(uv,2));
    geometry.setIndex(idx);
    fabric.side=T.DoubleSide;
    const mesh=add(scene,geometry,fabric,0,0,0);
    mesh.frustumCulled=false;
    const world=b=>b.getWorldPosition(new T.Vector3());
    return ()=>{
        const origin=world(hips);
        const axis=world(left).sub(world(right)).normalize();
        const rise=world(left).lerp(world(right),.5).sub(origin);
        const front=new T.Vector3().crossVectors(axis,rise).normalize();
        if (front.dot(new T.Vector3(0,0,1).applyQuaternion(root.quaternion))<0) front.negate();
        const stride=Math.max(0,...["LeftLeg","RightLeg"].map(key=>world(bone(key)).sub(origin).dot(front)));
        rows.forEach(([height,sweep,radius],i)=>{
            for(let j=0;j<count;j++) {
                const a=(2*j/(count-1)-1)*sweep;
                const p=origin.clone().addScaledVector(rise,height).addScaledVector(axis,.207*Math.sin(a))
                    .addScaledVector(front,(radius+Math.max(0,-height)*stride)*Math.cos(a));
                points.setXYZ(i*count+j,p.x,p.y,p.z);
            }
        });
        points.needsUpdate=true;
        geometry.computeVertexNormals();
    };
}

// Follow the animated upper arm, elbow and wrist with a continuous knitted sleeve.
function sleeve(scene, root, side, fabric) {
    const bones=["Arm","ForeArm","Hand"].map(key=>root.getObjectByName("mixamorig"+side+key));
    const rings=[0,.07,.18,.33,.48,.54,.67,.8,.89,.92,.99];
    const radius=[.032,.073,.077,.068,.064,.064,.06,.053,.051,.041,.039];
    const geometry=new T.BufferGeometry();
    const pos=new T.Float32BufferAttribute(new Float32Array(17*rings.length*3),3);
    const uv=[],idx=[];
    for(let i=0;i<rings.length;i++)for(let j=0;j<=16;j++) {
        const a=i*17+j;
        uv.push(j/48,rings[i]*.54);
        if(i && j)idx.push(a-18,a-1,a,a,a-17,a-18);
    }
    geometry.setAttribute("position",pos);
    geometry.setAttribute("uv",new T.Float32BufferAttribute(uv,2));
    geometry.setIndex(idx);
    fabric.side=T.DoubleSide;
    const mesh=add(scene,geometry,fabric,0,0,0);
    mesh.frustumCulled=false;
    const up=new T.Vector3(0,0,1);
    return ()=>{
        const path=bones.map(b=>b.getWorldPosition(new T.Vector3()));
        const axis=path[1].clone().sub(path[0]).normalize();
        const fore=path[2].clone().sub(path[1]).normalize();
        let normal=up.clone().applyQuaternion(root.quaternion);
        rings.forEach((v,i)=>{
            const centre=v<.5 ? path[0].clone().lerp(path[1],v*2) : path[1].clone().lerp(path[2],2*v-1);
            const tangent=axis.clone().lerp(fore,T.MathUtils.smoothstep(v,.32,.72)).normalize();
            const binormal=tangent.clone().cross(normal).normalize();
            normal=binormal.clone().cross(tangent);
            for(let j=0;j<=16;j++) {
                const a=j*Math.PI/8;
                const p=centre.clone().addScaledVector(normal,radius[i]*Math.cos(a)).addScaledVector(binormal,radius[i]*Math.sin(a));
                pos.setXYZ(17*i+j,p.x,p.y,p.z);
            }
        });
        pos.needsUpdate=true;
        geometry.computeVertexNormals();
    };
}
