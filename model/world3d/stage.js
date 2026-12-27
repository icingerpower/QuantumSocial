import * as T from "three";
import { GLTFLoader } from "./examples/jsm/loaders/GLTFLoader.js";
import { HDRLoader } from "./examples/jsm/loaders/HDRLoader.js";

import {dressSet, securityView, wardrobe} from "./stage_props.js";

const point = (x, y, z) => new T.Vector3(x, y, z);
const up = point(0, 1, 0);
const smooth = t => t * t * (3 - 2 * t);

function paint(width, height, draw) {
    const canvas = document.createElement("canvas");
    canvas.width = width;
    canvas.height = height;
    draw(canvas.getContext("2d"));
    const texture = new T.CanvasTexture(canvas);
    texture.colorSpace = T.SRGBColorSpace;
    texture.anisotropy = 8;
    return texture;
}

function room(scene, data, portrait, feed) {
    const { location, set } = data;
    let seed = set.seed;
    function random() {
        seed = (1664525 * seed + 1013904223) >>> 0;
        return seed / 4294967296;
    }
    function finish(color, roughness = .66, metalness = 0, map = null) {
        return new T.MeshStandardMaterial({ color, roughness, metalness, map });
    }
    function mesh(shape, material, x, y, z) {
        const obj = new T.Mesh(shape, material);
        obj.position.set(x, y, z);
        obj.castShadow = obj.receiveShadow = true;
        scene.add(obj);
        return obj;
    }
    function box(x, y, z, w, h, d, material) {
        return mesh(new T.BoxGeometry(w, h, d), material, x, y, z);
    }
    const brass = finish(0xdcae61, .26, .85);
    const iron = finish(0x24262a, .38, .52);
    const wall = finish(location.wallColorHex);
    const oak = finish(set.wood, .36, 0, paint(512, 512, ctx => {
        ctx.fillStyle = "#fff";
        ctx.fillRect(0, 0, 512, 512);
        for (let i = 0; i < 1600; i++) {
            ctx.fillStyle = "rgba(57,24,7," + random() * .22 + ")";
            ctx.fillRect(random() * 512, random() * 512, 20 + random() * 260, random() * 2);
        }
    }));
    const floor = finish(location.floorColorHex, .4, 0, oak.map);
    const linen = finish(0xece3d6);
    const court = set.type === "court";
    const office = set.type === "office" || court;
    if (/check(?:er)?(?:board|ed) (?:tile|floor)/i.test(location.description)) {
        const tiles=[finish(0x15181c),finish(0xdad7ce)];
        for(let i=0;i<16;i++) for(let j=0;j<16;j++)
            box(-3.75+i*.5,-.042,-2.75+j*.5,.499,.08,.499,tiles[(i+j)%2]);
    } else for (let i = 0; i < 41; ++i)
        box(0, -.042, -3 + .2 * i, 8, .08, .199, floor);
    box(0, 1.8, -3, 8, 3.6, .1, wall);
    box(-3.9, 1.8, 0, .1, 3.6, 8, wall);
    box(0, .1, -2.91, 8, .2, .08, oak);
    box(-3.81, .1, 0, .08, .2, 8, oak);
    box(0, 3.62, 0, 8, .06, 9, linen).castShadow = false;
    const skyline = paint(1536, 768, ctx => {
        const sky = ctx.createLinearGradient(0, 0, 0, 768);
        sky.addColorStop(0, "#88b4d2");
        sky.addColorStop(.65, "#f7e7d5");
        ctx.fillStyle = sky;
        ctx.fillRect(0, 0, 1536, 768);
        for (let layer = 0; layer < 3; layer++) {
            for (let x = 0; x < 1536; x += 70 + random() * 80) {
                const y = 160 + layer * 130 + random() * 270;
                ctx.fillStyle = ["#bec8cd", "#a0b0bb", "#778693"][layer];
                ctx.fillRect(x, y, 135, 768);
                for (let a = 0; a < 8; a++)
                    for (let b = 0; b < 32; b++) {
                        ctx.fillStyle = random() < .15 ? "#eedccb" : "#59728c55";
                        ctx.fillRect(x + a * 16 + 5, y + b * 18 + 10, 10, 13);
                    }
            }
        }
    });
    const outside = new T.MeshBasicMaterial({ map: skyline, side: T.DoubleSide, color: new T.Color(2, 2, 2) });
    const view = mesh(new T.PlaneGeometry(19, 9), outside, 7, 2, -1);
    view.rotation.y = -Math.PI / 2;
    view.castShadow = false;
    for (let z = -3; z < 5; z += 1.05) {
        box(3.8, 1.8, z, .12, 3.6, .05, iron);
        box(3.74, 1.8, z + .08, .12, 3.6, .1, linen);
    }
    for (const y of [.5, 2.45, 3.5])
        box(3.8, y, 1, .15, .06, 8, iron);
    box(3.8, .24, 1, .18, .48, 8, wall);
    const doorX = set.doorX;
    box(doorX, 1.21, -2.87, 1.29, 2.42, .12, oak);
    for (const y of [.52, 1.69]) {
        box(doorX, y, -2.8, .98, y < 1 ? .72 : 1.02, .04, oak);
    }
    const lock = mesh(new T.CylinderGeometry(.065, .065, .045, 48), brass, doorX + .43, 1.08, -2.75);
    lock.rotation.x = Math.PI / 2;
    const latch = box(doorX + .43, 1.08, -2.71, .1, .024, .027, brass);
    if (set.unlocked) latch.rotation.z = Math.PI / 2;
    box(doorX + .34, .94, -2.7, .23, .03, .04, brass);
    const bookColors = [0x20404b, 0x4a2224, 0x44332f, 0x162332, 0xb69b77].map(c => finish(c));
    if (office) {
        for (let i = 0; i < 3; i++)
            box(-3.61, 1.5, -2.8 + i * 2.15, .46, 3, .06, oak);
        for (let row = 0; row < 7; row++) {
            const y = .4 + row * .42;
            box(-3.6, y, -.65, .48, .055, 4.38, oak);
            for (let i = 0; i < 48; i++) {
                const h = .25 + random() * .1;
                const z = -2.72 + i * .087;
                const book = bookColors[Math.floor(random() * bookColors.length)];
                box(-3.58, y + h / 2 + .03, z, .34, h, .081, book);
                box(-3.408, y + .11, z, .004, .012, .078, brass);
            }
        }
    } else if (set.type === "hall") {
        box(3.55, 1.8, .85, .12, 3.6, 8, wall);
        box(0, .002, .8, 2.4, .009, 7.3, finish(0x42404b));
        for (const side of [-1, 1]) {
            const x = side < 0 ? -3.76 : 3.4;
            for (const z of [-1.6, .9, 3.4]) {
                box(x, 1.2, z, .13, 2.4, 1.24, oak);
                box(x - side * .11, 1.53, z, .09, .18, .32, brass);
                box(x - side * .12, .98, z - .36, .12, .03, .19, brass);
                const light = new T.PointLight(0xffcc88, 1.5, 2.2);
                light.position.set(x - side * .3, 1.76, z + .93);
                scene.add(light);
                box(x, 1.76, z + .93, .12, .39, .13, new T.MeshBasicMaterial({color: 0xffe6bb}));
            }
        }
    } else if (set.type === "residence") {
        box(-3.48, .43, -.4, .72, .86, 3.8, oak);
        box(-3.48, .88, -.4, .77, .05, 3.85, linen);
        for (let i = 0; i < 5; i++)
            box(-3.1, .7, -2 + i * .79, .05, .025, .32, brass);
    }
    const panels = court ? 22 : 10;
    for (let i = 0; i < panels; i++)
        box(-3.7 + i * .2, 1.8, -2.89, .17, 3.6, .08, oak);
    for (const prop of (set.furnishings || []).slice(0, 12)) {
        if (!Number.isFinite(prop?.x) || !Number.isFinite(prop.z)) continue;
        const x = T.MathUtils.clamp(prop.x, -3.15, 3.15);
        const z = T.MathUtils.clamp(prop.z, -2.5, 2);
        if (prop.item === "rug") {
            box(x, .004, z, 3.65, .01, 2.45, finish(0x514139));
            box(x, .01, z, 3.5, .01, 2.3, finish(0xb39472));
        } else if (prop.item === "bench") {
            for (const dx of [-.77, .77])
                for (const dz of [-.24, .24])
                    box(x + dx, .18, z + dz, .055, .36, .055, brass);
            box(x, .35, z, 1.82, .09, .72, oak);
            for (const dx of [-.45, .45]) box(x + dx, .46, z, .89, .14, .7, linen);
            box(x, .7, z - .31, 1.8, .49, .14, linen);
        } else if (prop.item === "plant") {
            mesh(new T.CylinderGeometry(.24, .15, .41, 32), linen, x, .21, z);
            const leaf = finish(0x2a5535);
            for (let i = 0; i < 21; i++) {
                const height = .29 + .45 * random();
                const stem = mesh(new T.SphereGeometry(1, 12, 8), leaf, x, .39, z);
                stem.scale.set(.073, height, .021);
                stem.rotation.order = "YXZ";
                stem.rotation.set(.16 + random() * .72, i * 2.4, 0);
                stem.translateY(height * .85);
            }
        }
    }
    const table = set.table;
    const [x, y, z] = table;
    const decor = [location.name, location.description, ...(location.keyProps || [])].join(" ");
    const curved = /(?:curved|rounded|semicircular|crescent)[^.,]{0,20}(?:counter|desk|bar)/i.test(decor);
    const marble = /marble/i.test(decor);
    const medical = /hospital|medical|nurs(?:e|ing)|clinic|pharmacy/i.test(decor);
    const workbench = /repair|garage|lab(?:oratory)?\b|workshop/i.test(decor);
    const glassCase = /glass (?:display|counter|case|repair)/i.test(decor);
    const stone = marble ? finish(/green|jade|emerald/i.test(decor)?0x185845:0xb1aba8,.21,0,paint(512,512,ctx=>{
        ctx.fillStyle="#ffffff";
        ctx.fillRect(0,0,512,512);
        for(let i=0;i<60;i++) {
            ctx.beginPath();
            ctx.strokeStyle="rgba(45,70,62,.24)";
            ctx.lineWidth=.5+random()*4;
            const y=random()*750;
            for(let x=0;x<=512;x+=5)
                ctx.lineTo(x,y-x*.65+Math.sin(x*.027)*21+7*random());
            ctx.stroke();
        }
    })) : null;
    const base=stone || (medical?finish(0x298181):workbench?finish(0x47535a):oak);
    const surface=stone || (workbench?finish(0x25292e):office?oak:linen);
    const trim=medical?linen:workbench?iron:brass;
    function counter(width,h,depth,height,mat) {
        const part=new T.BoxGeometry(width,h,depth,curved?40:1);
        if(curved) {
            const pos=part.attributes.position;
            for(let i=0;i<pos.count;i++) {
                const u=pos.getX(i);
                pos.setZ(i,pos.getZ(i)+.11-.32*u*u);
            }
            part.computeVertexNormals();
        }
        mesh(part,mat,x,height,z);
    }
    counter(2.55,.8,.79,y-.42,base);
    counter(2.75,.09,.96,y-.045,surface);
    counter(2.68,.01,.94,y-.1,trim);
    if(curved) {
        counter(2.59,.04,.81,y-.66,trim);
        counter(2.59,.035,.81,y-.17,trim);
    }
    if(glassCase) {
        const pane=finish(0x7bced1,.1,.33);
        pane.transparent=true;
        // The lens must focus on evidence behind the glass, not on the pane.
        pane.depthWrite=false;
        pane.opacity=.28;
        box(x,y+.26,z+.423,2.7,.52,.008,pane);
        for(const dx of [-1.34,1.34]) box(x+dx,y+.26,z+.423,.022,.52,.022,iron);
        box(x,y+.52,z+.423,2.7,.02,.02,iron);
    }
    const folder = box(x - .13, y + .012, z, .29, .022, .36, finish(0x78452d));
    folder.rotation.y = -.25;
    const paper = finish(0xfffaf1, .8, 0, paint(768, 1024, ctx => {
        ctx.fillStyle = "#fffdf7";
        ctx.fillRect(0, 0, 768, 1024);
        ctx.fillStyle = "#253646";
        ctx.font = "bold 38px Georgia";
        ctx.fillText(set.document, 68, 105, 640);
        ctx.fillRect(68, 138, 620, 4);
        const copy = set.lines || [
            "I have reviewed the attached exhibits and certify that these",
            "copies are complete and accurate to the best of my knowledge.",
            "",
            "Exhibit A     Correspondence and notices",
            "Exhibit B     Copies of the signed originals",
            "Exhibit C     Receipt and delivery record",
            "",
            "The original papers are available for inspection on request."
        ];
        ctx.font = "21px Georgia";
        copy.slice(0, 15).forEach((line, i) => ctx.fillText(line, 68, 225 + i * 36, 630));
        ctx.font = "bold 18px Georgia";
        ctx.fillText("SIGNATURE", 68, 795);
        ctx.fillRect(68, 923, 376, 2);
        ctx.strokeStyle = "#213a62";
        ctx.lineWidth = 3;
        ctx.beginPath();
        for (let i = 0; i < 80; i++)
            ctx.lineTo(98 + 2.5 * i + 21 * Math.sin(i), 898 + Math.sin(i * 1.1) * 28 * (1 - i / 80));
        ctx.stroke();
        ctx.beginPath();
        ctx.strokeStyle = "#b34e39";
        ctx.lineWidth = 8;
        ctx.arc(585, 867, 72, 0, Math.PI * 2);
        ctx.stroke();
    }));
    const document = mesh(new T.PlaneGeometry(.236, .312), paper, x - .12, y + .024, z);
    document.rotation.order = "YXZ";
    document.rotation.set(-Math.PI / 2, -.24, 0);
    const pen = mesh(new T.CylinderGeometry(.005, .005, .148, 20), iron, x + .055, y + .007, z);
    pen.rotation.x = 1.57;
    pen.rotation.z = .3;
    const phone = box(x + .24, y + .006, z + .08, .078, .012, .158, iron);
    const screen = box(phone.position.x, y + .013, phone.position.z, .071, .002, .149, finish(0x132331, .12, .32));
    const display = paint(300, 610, ctx => {
        ctx.fillStyle = "#0e1821";
        ctx.fillRect(0, 0, 300, 610);
        if (data.shot.activeCall) {
            ctx.fillStyle = "#132431";
            ctx.fillRect(0, 0, 300, 610);
            ctx.fillStyle = "#f4f4f4";
            ctx.textAlign = "center";
            ctx.font = "42px sans-serif";
            ctx.fillText(set.phoneTitle || "Incoming call", 150, 130, 270);
            ctx.font = "26px sans-serif";
            ctx.fillText(set.phoneText || "Mobile", 150, 192, 265);
            ctx.fillStyle = "#ca4239";
            ctx.beginPath();
            ctx.arc(150, 485, 34, 0, Math.PI * 2);
            ctx.fill();
        } else {
            const grad = ctx.createLinearGradient(0, 0, 300, 610);
            grad.addColorStop(0, "#16212c");
            grad.addColorStop(1, "#0a1017");
            ctx.fillStyle = grad;
            ctx.fillRect(0, 0, 300, 610);
            ctx.fillStyle = "rgba(255,255,255,0.14)";
            ctx.fillRect(92, 574, 116, 6);
        }
    });
    const glass = mesh(new T.PlaneGeometry(.067, .144), new T.MeshBasicMaterial({map: display}),
                       phone.position.x, y + .0145, phone.position.z);
    glass.rotation.x = -Math.PI / 2;
    phone.visible = screen.visible = glass.visible = !set.phoneHolder;
    // Matte-black conference desk telephone with keypad & mute LED (distinct from smartphone)
    const deskPhone = box(x + .54, y + .022, z + .02, .22, .042, .18, iron);
    box(x + .54, y + .052, z - .04, .18, .022, .055, finish(0x1b1e23, .35, .4));
    for (let r = 0; r < 4; r++)
        for (let c = 0; c < 3; c++)
            box(x + .485 + c * .028, y + .046, z + .02 + r * .022, .018, .008, .014, finish(0x2f333a, .45, .2));
    box(x + .60, y + .046, z + .055, .022, .008, .014, new T.MeshBasicMaterial({color: 0xcc2b2b}));
    const deskEnd = scene.children.length;
    // Folded/open local newspaper prop with scene-specific headline when requested
    const newsTex = paint(768, 512, ctx => {
        ctx.fillStyle = "#ece9df";
        ctx.fillRect(0, 0, 768, 512);
        ctx.fillStyle = "#1b1d20";
        ctx.textAlign = "center";
        ctx.font = "bold 28px Georgia";
        ctx.fillText("THE DAILY CHRONICLE", 384, 54);
        ctx.fillRect(48, 70, 672, 4);
        const headline = data.shot.newspaperHeadline || "LOCAL EDITION — FRONT PAGE REPORT";
        ctx.textAlign = "left";
        ctx.font = "bold 40px Georgia";
        const words = headline.split(/\s+/);
        let line = "";
        let yy = 128;
        for (const w of words) {
            const next = line ? line + " " + w : w;
            if (ctx.measureText(next).width > 650 && line) {
                ctx.fillText(line, 56, yy, 656);
                line = w;
                yy += 50;
            } else {
                line = next;
            }
        }
        if (line) ctx.fillText(line, 56, yy, 656);
        ctx.fillStyle = "#4c5056";
        for (let col = 0; col < 3; col++) {
            for (let row = 0; row < 8; row++) {
                ctx.fillRect(56 + col * 224, yy + 36 + row * 22, 198, 8);
            }
        }
    });
    const newspaper = box(x - .58, y + .009, z + .08, .36, .012, .26, finish(0xf0ede4, .88, 0, newsTex));
    newspaper.rotation.y = .14;
    // Executive leather conference chairs (ensures chair references & pulled-out seat beats are visible)
    const leather = finish(0x1f2126, .48, .12);
    const chrome = finish(0xc9ced4, .22, .88);
    function executiveChair(cx, cz, rotY) {
        const g = new T.Group();
        g.position.set(cx, 0, cz);
        g.rotation.y = rotY;
        const addPart = (geo, mat, px, py, pz) => {
            const m = new T.Mesh(geo, mat);
            m.position.set(px, py, pz);
            m.castShadow = m.receiveShadow = true;
            g.add(m);
            return m;
        };
        addPart(new T.CylinderGeometry(.024, .024, .42, 16), chrome, 0, .24, 0);
        for (let a = 0; a < 5; a++) {
            const ang = (a / 5) * Math.PI * 2;
            const leg = addPart(new T.BoxGeometry(.032, .026, .31), chrome, Math.sin(ang) * .15, .06, Math.cos(ang) * .15);
            leg.rotation.y = ang;
        }
        addPart(new T.BoxGeometry(.54, .09, .50), leather, 0, .47, 0);
        addPart(new T.BoxGeometry(.52, .62, .09), leather, 0, .81, -.22);
        for (const sx of [-.27, .27]) {
            addPart(new T.BoxGeometry(.05, .20, .05), chrome, sx, .58, -.02);
            addPart(new T.BoxGeometry(.065, .045, .36), leather, sx, .68, -.03);
        }
        scene.add(g);
        return g;
    }
    let pulledChair = null;
    if (office) {
        executiveChair(x - .62, z - .62, 0);
        executiveChair(x + .62, z - .62, 0);
        const startChairZ = z + .54;
        const pulledChairZ = z + .88;
        const alreadyPulled = Boolean(set.chairPulledOut || data.shot.chairPulledOut) && !data.shot.pullChairNow;
        pulledChair = executiveChair(x - .52, alreadyPulled ? pulledChairZ : startChairZ, Math.PI + (alreadyPulled ? .24 : 0));
        pulledChair.userData = { startChairZ, pulledChairZ };
    }
    const ring = mesh(new T.TorusGeometry(.023, .0024, 10, 40), brass, x + .39, y + .004, z);
    ring.rotation.x = Math.PI / 2;
    for (const side of [-1, 1]) {
        box(x + .39 + side * .012, y + .004, z + .048, .008, .005, .06, brass);
        box(x + .39 + side * .012, y + .005, z + .025, .018, .006, .018, brass);
        for (let i = 0; i < 3; i++)
            box(x + .395 + side * .012, y + .004, z + .061 + .007 * i, .009, .004, .004, brass);
    }
    if (office && !set.conference) {
        const lampX = x - .91;
        mesh(new T.CylinderGeometry(.11, .13, .04, 40), brass, lampX, y + .02, z);
        mesh(new T.CylinderGeometry(.013, .018, .43, 24), brass, lampX, y + .22, z);
        const shade = finish(0x154039, .21, .3);
        mesh(new T.CylinderGeometry(.13, .21, .18, 40), shade, lampX, y + .45, z);
        const bulb = new T.PointLight(0xffbb66, .7, 1.2);
        bulb.position.set(lampX, y + .3, z);
        scene.add(bulb);
    }
    if (set.fixture && data.shot.detail === "document" && data.characters.length) {
        // Do not put unrelated legal paperwork and telephone sets on every workbench.
        for (const prop of scene.children.slice(scene.children.indexOf(folder),deskEnd))
            prop.visible=false;
    }
    const feature = dressSet(scene, data, portrait, paint, feed);
    const detail = data.shot.detail;
    return {
        focus: feature || ({lock, keys: ring, phone: screen, desk_phone: deskPhone, newspaper, chair: pulledChair || document, document})[detail] || document,
        animate(t) {
            feature?.userData?.animate?.(t);
            if (!set.unlocked && !data.shot.stillLock && detail === "lock") latch.rotation.z = 1.57 * smooth(Math.min(1, t * 1.6));
            if (pulledChair && data.shot.pullChairNow) {
                const k = smooth(Math.min(1, t * 1.35));
                pulledChair.position.z = T.MathUtils.lerp(pulledChair.userData.startChairZ, pulledChair.userData.pulledChairZ, k);
                pulledChair.rotation.y = Math.PI + .24 * k;
            }
        }
    };
}

async function actor(scene, person, data) {
    const glb = await new GLTFLoader().loadAsync(person.model);
    const root = glb.scene;
    const id = person.id;
    const shot = data.shot;
    const mark = data.set.marks[id];
    const start = point(...mark);
    const target = point(...(data.set.marks[person.lookAt] || [-mark[0], 0, .23]));
    const direction = target.clone().sub(start).normalize();
    const yaw = Math.atan2(direction.x, direction.z);
    const speaker = id === data.scene.speakerId;
    const focus = id === shot.focus;
    const walking = focus && shot.move === "Walk" && shot.from;
    const origin = walking ? point(...shot.from) : start;
    const walkYaw = Math.atan2(start.x - origin.x, start.z - origin.z);
    const strideTime = Math.min(data.durationSec * .85, Math.max(.68, start.distanceTo(origin) / 1.18));
    let motion = focus ? shot.move : "Idle";
    if (data.set.phoneHolder === id && !walking) motion = "Phone";
    const clip = glb.animations.find(a => a.name === motion) || glb.animations[0];
    // The captured clips have their own unrelated dialogue baked into the jaw
    // and lips. Only the locked audio should animate these parts of the face.
    for (const take of glb.animations) {
        take.tracks = take.tracks.filter(track => !/Bip01.*(Jaw|Mouth|Lip|lip|Tongue|Masseter|Caninus)/.test(track.name));
    }
    const mixer = new T.AnimationMixer(root);
    const action = mixer.clipAction(clip).play();
    const rest = walking ? mixer.clipAction(glb.animations.find(a => a.name === "Idle")).play() : null;
    if (rest) rest.weight = 0;
    const head = root.getObjectByName("mixamorigHead");
    const handset = motion === "Phone" ? new T.Mesh(new T.BoxGeometry(.012, .15, .076),
        new T.MeshStandardMaterial({color: 0x141619, metalness: .48})) : null;
    if (handset) scene.add(handset);
    const hips = root.getObjectByName("mixamorigHips");
    const eyeL = root.getObjectByName("mixamorigLeftEye");
    const eyeR = root.getObjectByName("mixamorigRightEye");
    const face = root.getObjectByName("Body");
    const shapes = face.morphTargetDictionary;
    const values = face.morphTargetInfluences;
    function morph(key, value) {
        if (key in shapes) values[shapes[key]] = value;
    }
    const updateProps = wardrobe(root, person, scene, data, paint);
    scene.add(root);
    mixer.setTime(0);
    const eye = () => eyeL.getWorldPosition(point()).lerp(eyeR.getWorldPosition(point()), .5);
    root.scale.multiplyScalar((person.heightMeters - .113) / eye().y);
    let phase = (shot.index * 1.73 + person.modelIndex * .77) % clip.duration;
    if (motion === "Argue") phase = 6.1;
    if (motion === "Phone") phase = 5 + phase % 22;
    const blinkPhase = .83 + (shot.index * .71 + person.modelIndex * .47) % 2;
    const happy = /triumph|upgrade/.test(data.scene.mood);
    return {
        id, eye, start,
        animate(frame, t) {
            const sec = frame / data.fps;
            const arrival = walking ? smooth(Math.min(1, Math.max(0, (sec - strideTime + .24) / .42))) : 1;
            if (walking) {
                rest.weight = arrival;
                action.weight = 1 - arrival;
            }
            mixer.setTime(walking ? sec : phase + sec * .86);
            // Keep the captured hip sway but remove horizontal root drift between cuts.
            root.rotation.y = walking ? T.MathUtils.lerp(walkYaw, yaw * .86, arrival) : yaw * .86;
            root.position.set(0, 0, 0);
            const center = hips.getWorldPosition(point());
            root.position.lerpVectors(origin, start, Math.min(1, sec / strideTime));
            root.position.x -= center.x;
            root.position.z -= center.z;
            root.updateMatrixWorld(true);
            // Correct the captured head direction in world space, preserving pitch and nods.
            const across = eyeL.getWorldPosition(point()).sub(eyeR.getWorldPosition(point())).normalize();
            const forward = across.cross(up);
            const delta = (walking ? root.rotation.y : yaw) - Math.atan2(forward.x, forward.z);
            const correction = Math.atan2(Math.sin(delta), Math.cos(delta)) * .78;
            const localUp = up.clone().applyQuaternion(head.getWorldQuaternion(new T.Quaternion()).invert());
            head.rotateOnAxis(localUp, correction);
            if (handset) {
                const right = eyeR.getWorldPosition(point()).sub(eyeL.getWorldPosition(point())).normalize();
                const front = up.clone().cross(right).normalize();
                handset.position.copy(eye()).addScaledVector(right, .092).addScaledVector(front, -.051);
                handset.position.y -= .044;
                handset.rotation.order = "YXZ";
                handset.rotation.set(-.31, Math.atan2(front.x, front.z), .04);
            }
            updateProps();
            const level = index => data.speech[index] || 0;
            const amplitude = speaker ? .6 * level(frame) + .2 * (level(frame - 1) + level(frame + 1)) : 0;
            const blink = Math.max(0, 1 - Math.abs((sec - blinkPhase) % 3.2) / .094);
            morph("jawOpen", amplitude * .51);
            morph("mouthFunnel", amplitude * (.18 + .16 * Math.sin(sec * 14)));
            morph("browInnerUp", happy ? .06 : .23 + .18 * Math.sin(sec * 3));
            for (const side of ["Left", "Right"]) {
                morph("eyeBlink" + side, blink);
                morph("mouthSmile" + side, happy ? .32 : 0);
                morph("browDown" + side, happy ? 0 : .38 + .13 * Math.sin(sec * 2));
                morph("mouthLowerDown" + side, amplitude * .24);
                morph("eyeSquint" + side, .14);
            }
        }
    };
}

function frameShot(camera, data, actors, prop, t) {
    const shot = data.shot;
    const focus = actors.find(a => a.id === shot.focus) || actors[0];
    const other = actors.find(a => a.id === shot.listener) || actors.find(a => a !== focus);
    const progress = shot.static ? .5 : smooth(t);
    const travel = (progress - .5) * (shot.pull ? -1 : 1);
    let at;
    let offset;
    camera.fov = 33;
    if (!focus) {
        at = prop.position.clone();
        if (shot.detail === "custom" && prop.userData?.distance) {
            offset = prop.userData.overhead ? point(.02,prop.userData.distance,.14)
                                             : point(.02,.055,prop.userData.distance);
        } else if (shot.detail === "room") {
            at = point(0,1.35,-1.7);
            offset = point(.38, .25, 4.12);
            camera.fov = 46;
        } else if (shot.detail === "heels" || shot.detail === "trainers") {
            at.y += .079;
            offset = point(.33,.32,1.04);
        } else if (shot.detail === "lapel") {
            at.x += .071;
            offset = point(.03,.055,1.63);
        } else if (shot.detail === "cuff") {
            offset = point(.028,.39,.11);
        } else if (shot.detail === "tablet") {
            offset = shot.handheld ? point(.024,.225,.766) : point(.026,.19,.63);
        } else if (shot.detail === "rope") {
            offset = point(.79,.18,.64);
        } else if (shot.detail === "terminal") {
            at.y += .038;
            at.z -= .028;
            offset = point(.034,.49,.265);
        } else if (shot.detail === "clock") {
            offset = point(.14,-.12,1.66);
        } else if (shot.detail === "security_camera") {
            at.z += .14;
            offset = point(-.36,-.23,.74);
        } else if (shot.detail === "card") {
            offset = point(.03,.06,1.25);
        } else if (shot.detail === "portrait") {
            offset = point(.02,0,3.8);
        } else if (shot.detail === "cake" || shot.detail === "bouquet") {
            at.y += .21;
            offset = point(.39,.5,1.77);
        } else if (shot.detail === "book" || shot.detail === "bread") {
            at.y += .025;
            offset = point(.07,1.05,.48).multiplyScalar(shot.detail==="bread"?1.43:1);
        } else if (shot.detail === "lock") {
            offset = point(.22, .09, .49);
        } else if (shot.detail === "chair") {
            at.y = .42;
            offset = point(.52, .38, 1.15);
        } else if (shot.detail === "desk_phone" || shot.detail === "newspaper") {
            offset = point(.10, .48, .28);
        } else {
            offset = point(.072, .36, .17);
            if (shot.detail === "document") offset.multiplyScalar(2.65);
        }
        offset.x += .065 * travel;
    } else if (shot.reference && actors.length===1) {
        at=focus.start.clone().add(point(0,.92,0));
        offset=point(focus.start.x>0?-1.5:1.5,.09,3.35);
    } else if (shot.holder && actors.some(a=>a.id===shot.holder)) {
        const owner=actors.find(a=>a.id===shot.holder);
        at=owner.eye().add(point(0,-.63,0));
        offset=point(owner.start.x>0?-1.4:1.4,.15,3.04);
    } else if (data.set.portrait && actors.length===1 && shot.detail==="portrait" && !data.scene.dialogueText) {
        at = point(focus.start.x*.55,1.43,-.6);
        offset = point(focus.start.x*.4,.04,3.65);
    } else if (shot.size === "wide" && actors.length > 1) {
        const bounds = new T.Box3().setFromPoints(actors.map(a => a.start));
        at = bounds.getCenter(point());
        at.y = 1.18;
        offset = point(.72 * travel, .16, Math.max(4.4, (bounds.max.x - bounds.min.x + .68) * 3.1));
        camera.fov = 39;
    } else {
        const eye = focus.eye();
        if (!focus.anchor) focus.anchor = eye.clone();
        if (shot.move !== "Walk") eye.lerp(focus.anchor, shot.move === "Argue" ? .32 : .72);
        const opposite = data.set.marks[shot.listener];
        const side = focus.start.x > (opposite ? opposite[0] : 0) ? -1 : 1;
        const low = shot.low ? -.29 : shot.high ? .28 : .02;
        const distance = ({tight: .86, close: 1.18, medium: 1.82, wide: 2.85})[shot.size];
        const axisAngle = opposite ? Math.atan2(opposite[2] - focus.start.z, Math.abs(opposite[0] - focus.start.x)) : 0;
        const angle = shot.angle - axisAngle + travel * .085;
        at = eye.clone();
        at.y -= distance * .112;
        at.x += side * distance * .047;
        offset = point(side * Math.sin(angle), low, Math.cos(angle)).multiplyScalar(distance);
        offset.y -= at.y - eye.y;
        if (shot.shoulder && other) {
            if (!other.anchor) other.anchor = other.eye();
            const near = other.anchor;
            const axis = near.clone().sub(at);
            axis.y = 0;
            axis.normalize();
            const normal = point(-axis.z, 0, axis.x).multiplyScalar(side);
            offset = near.clone().sub(at).addScaledVector(axis, .64).addScaledVector(normal, .34);
            offset.y += .06;
            at.x += side * .024;
            at.z -= .085;
        }
        if (!shot.shoulder) offset.multiplyScalar(1 - travel * .12);
    }
    camera.position.copy(at).add(offset);
    camera.lookAt(at);
    camera.updateProjectionMatrix();
}

export async function stage(data) {
    const scene = new T.Scene();
    const renderer = new T.WebGLRenderer({ antialias: true, preserveDrawingBuffer: true });
    renderer.setSize(data.width, data.height);
    renderer.toneMapping = T.ACESFilmicToneMapping;
    renderer.toneMappingExposure = .91;
    renderer.shadowMap.enabled = true;
    renderer.shadowMap.type = T.PCFSoftShadowMap;
    scene.background = new T.Color(0xe4e7e8);
    scene.environment = await new HDRLoader().loadAsync("studio.hdr");
    scene.environment.mapping = T.EquirectangularReflectionMapping;
    scene.environmentIntensity = .55;
    const sun = new T.DirectionalLight(data.set.warm ? 0xffd6a2 : 0xffeed9, 1.86);
    sun.position.set(4.8, 3.5, 2.3);
    sun.castShadow = true;
    sun.shadow.mapSize.set(2048, 2048);
    Object.assign(sun.shadow.camera, {left: -4, right: 4, top: 4, bottom: -4, near: .1, far: 14});
    sun.shadow.normalBias = .006;
    sun.shadow.bias = -.00012;
    const rim = new T.DirectionalLight(0xffdfbb, 1.6);
    rim.position.set(-2, 3, -3);
    scene.add(sun, rim, new T.HemisphereLight(0xf1f6ff, 0xdbc0aa, .62));
    const camera = new T.PerspectiveCamera(33, data.width / data.height, .025, 40);
    let portrait;
    if (data.set.portrait) {
        const subject = data.set.portrait;
        const studio = new T.Scene();
        studio.environment = scene.environment;
        studio.background = new T.Color(0x825948);
        studio.add(new T.HemisphereLight(0xfff1de,0xd7bba2,1.3));
        const key = new T.DirectionalLight(0xffe6bf,1.8);
        key.position.set(1,2,3);
        studio.add(key);
        const sitter = await actor(studio, {...subject,lookAt:"lens"}, {...data, portraitSession:true,
            set:{marks:{[subject.id]:[0,0,0],lens:[0,0,2]}},
            shot:{move:"Idle",index:0}, scene:{mood:"triumph"}});
        sitter.animate(0,0);
        const centre = sitter.eye();
        centre.y-=.088;
        const lens = new T.PerspectiveCamera(29,.75,.03,5);
        lens.position.copy(centre).add(point(.04,.1,1.1));
        lens.lookAt(centre);
        const target = new T.WebGLRenderTarget(384,512);
        renderer.setRenderTarget(target);
        renderer.render(studio,lens);
        renderer.setRenderTarget(null);
        portrait=target.texture;
    }
    const set = room(scene, data, portrait, securityView(renderer, scene, data));
    const actors = await Promise.all(data.characters.map(c => actor(scene, c, data)));
    // Focus at the subject plane. Sample the actual depth buffer so near shoulders
    // and distant walls fall out of focus independently as the lens moves.
    const film = new T.WebGLRenderTarget(data.width, data.height, {
        samples: 4, type: T.HalfFloatType, depthTexture: new T.DepthTexture(data.width, data.height)
    });
    const lens = new T.ShaderMaterial({
        defines: { MANGA: Number(data.styleId === "manga"), CARTOON: Number(data.styleId === "cartoon") },
        uniforms: {
            film: {value: film.texture}, zMap: {value: film.depthTexture},
            focus: {value: 1}, pixel: {value: new T.Vector2(1 / data.width, 1 / data.height)}
        },
        vertexShader: `varying vec2 coord;
            void main() { coord = uv; gl_Position = vec4(position.xy, 0., 1.); }`,
        fragmentShader: `varying vec2 coord;
            uniform sampler2D film, zMap;
            uniform float focus;
            uniform vec2 pixel;
            void main() {
                float z = texture2D(zMap, coord).r;
                float distance = 1. / (40. - z * 39.975);
                float radius = clamp((abs(distance - focus) / distance - .15) * 6., 0., 5.);
                vec3 rgb = texture2D(film, coord).rgb;
                if (radius > .4) {
                    for (int i = 1; i <= 20; ++i) {
                        float a = float(i) * 2.4;
                        vec2 delta = vec2(cos(a), sin(a)) * sqrt(float(i) / 20.);
                        rgb += texture2D(film, coord + radius * delta * pixel).rgb;
                    }
                    rgb /= 21.;
                }
                gl_FragColor = vec4(rgb, 1.);
                #include <tonemapping_fragment>
                #include <colorspace_fragment>
                #if MANGA || CARTOON
                    vec3 color = gl_FragColor.rgb;
                    float luma = dot(color, vec3(.299, .587, .114));
                    float edge = smoothstep(.06, .25, fwidth(luma) + fwidth(distance) / distance);
                    #if MANGA
                        float shade = floor(luma * 5. + .4) / 5.;
                        color = vec3(shade) * vec3(1., .99, .95);
                    #else
                        color = mix(vec3(luma), color, 1.45);
                        color = mix(color, floor(color * 8. + .5) / 8., .52);
                        edge *= .45;
                    #endif
                    gl_FragColor.rgb = mix(color, vec3(.055,.04,.07), edge);
                #endif
            }`
    });
    const quad = new T.Mesh(new T.PlaneGeometry(2, 2), lens);
    quad.frustumCulled = false;
    return (frame, t) => {
        for (const a of actors) a.animate(frame, t);
        set.animate(t);
        frameShot(camera, data, actors, set.focus, t);
        lens.uniforms.focus.value = camera.position.distanceTo(actors.length ? actors[0].eye() : set.focus.position);
        renderer.setRenderTarget(film);
        renderer.render(scene, camera);
        renderer.setRenderTarget(null);
        renderer.render(quad, camera);
        if (renderer.getContext().isContextLost()) throw Error("WebGL context lost");
        return renderer.domElement.toDataURL("image/jpeg", .96);
    };
}
