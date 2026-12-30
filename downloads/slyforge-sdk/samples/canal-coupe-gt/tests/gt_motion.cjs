// CI only. Pass main.wasm, files/vehicles.json and the corresponding body.glb.
// The SDK's coupe-motion.js <main.wasm> separately checks the original policy.
const fs = require("node:fs");
const assert = require("node:assert/strict");
const [wasmPath, settingsPath, modelPath] = process.argv.slice(2);
const vehicle = JSON.parse(fs.readFileSync(settingsPath, "utf8")).vehicles[0];
assert.equal(vehicle.id, "canal-coupe-gt");
const drive = vehicle.drive;
const top = drive.speedKmh / .036, back = drive.reverseKmh / .036;
const limit = drive.steerDegrees * Math.PI / 180;
const glb = fs.readFileSync(modelPath);
const doc = JSON.parse(glb.toString("utf8", 20, 20 + glb.readUInt32LE(12)));
const parts = ["steering", "speed_needle", "rpm_needle", "accelerator", "brake", "selector"];
const nodes = parts.map(name => doc.nodes.findIndex(n => n.name === "gt_" + name));
assert.equal(new Set(nodes).size, 6);
assert.ok(nodes.every(i => i >= 0 && doc.nodes[i].mesh !== undefined));
function pivot(i) {
    let xyz = [0, 0, 0];
    for (let depth = 0; i >= 0; ++depth) {
        assert.ok(depth < doc.nodes.length, "cyclic GLB");
        const t = doc.nodes[i].translation || [0, 0, 0];
        xyz = xyz.map((v, j) => v + t[j]);
        i = doc.nodes.findIndex(n => n.children?.includes(i));
    }
    return xyz;
}
const pivots = nodes.map(pivot);
const shaft = [0, -.28, .96], pedal = [-1, 0, 0];
const axes = [shaft, shaft, shaft, pedal, pedal, [1, 0, 0]];
const ranges = [[-34, 34], [0, 240], [0, 240], [0, 12], [0, 8], [-10, 8]];
const near = (a, b, tol = .00001) => assert.ok(Math.abs(a - b) <= tol, [a, b, tol].join(" / "));
const text = (b, p, length) => b.toString("utf8", p, p + length).split("\0")[0];
const input = Buffer.alloc(76);
let reply, reads;
const mod = new WebAssembly.Instance(new WebAssembly.Module(fs.readFileSync(wasmPath)), {sly: {
    sly_mod_read_frame(ptr, bytes) {
        assert.equal(++reads, 1);
        assert.equal(bytes, 76);
        new Uint8Array(mod.exports.memory.buffer, ptr, bytes).set(input);
        return 0;
    },
    sly_mod_submit_frame(ptr, bytes) {
        assert.equal(reply, undefined);
        reply = Buffer.from(new Uint8Array(mod.exports.memory.buffer, ptr, bytes));
        return 0;
    }
}});
assert.equal(mod.exports.sly_mod_init(), 0);
const FORWARD = 1, REVERSE = 2, CONTACT = 4, DRIVE = 8, PARK = 64;
const sizes = {16: 636, 17: 312, 19: 40, 20: 496, 21: 140, 22: 1420};
function call(phase, flags = 0, dt = 0, ints = {}, floats = {}) {
    input.fill(0);
    input.writeUInt32LE(2, 0);
    input.writeUInt32LE(phase, 4);
    input.writeUInt32LE(flags, 8);
    for (const [word, value] of Object.entries(ints)) input.writeInt32LE(value, 4 * word);
    for (const [word, value] of Object.entries(floats)) input.writeFloatLE(value, 4 * word);
    reply = undefined;
    reads = 0;
    mod.exports.sly_mod_update(dt);
    assert.ok(reply, "missing response to " + phase);
    assert.equal(reply.length, sizes[phase] || 28);
    assert.equal(reply.readUInt32LE(0), 2);
    assert.equal(reply.readUInt32LE(4), phase);
    return reply;
}

for (const mask of [0, 512, 1024, 2048, 3584])
    assert.equal(call(10, 0, 0, {3: mask}).readUInt32LE(20), 1 | mask);
const layout = call(21);
assert.equal(layout.readUInt32LE(8), nodes.length);
assert.deepEqual(nodes.map((_, i) => layout.readUInt32LE(12 + i * 4)), nodes);
const motion = call(19);
near(motion.readFloatLE(28), .72);
near(motion.readFloatLE(32), .58);
near(motion.readFloatLE(36), 1);
const garage = call(20);
assert.equal(text(garage, 40, 48), "Canal Coupe GT");
assert.equal(garage.readUInt32LE(88), 0xf3ac47ff);
assert.ok(garage.readUInt32LE(92) >= 1 && garage.readUInt32LE(92) <= 20);
for (const [language, enter, exit] of [[0, "Get in", "Get out"], [5, "Instappen", "Uitstappen"], [8, "", ""]]) {
    for (const [flags, rows, prompt] of [[0, 1, enter], [PARK, 2, enter], [DRIVE, 0, exit]]) {
        const menu = call(17, flags, 0, {6: language});
        assert.equal(menu.readUInt32LE(8), rows);
        assert.equal(menu.readUInt32LE(12), 0); // Triangle
        assert.equal(text(menu, 64, 48), prompt);
    }
}
const door = (v, d, h, hp = 100, approach = 1) =>
    call(8, PARK, 0, {3: hp, 6: approach}, {4: d, 5: h, 10: v});
const reach = door(-110, 145, 155);
assert.equal(reach.readUInt32LE(20), 7);
near(reach.readFloatLE(8), 35);
near(reach.readFloatLE(12), .48);
near(reach.readFloatLE(16), 2.5);
assert.equal(door(0, 15, 5, 100, 0).readUInt32LE(20), 3);
for (const args of [[111, 10, 10], [-111, 10, 10], [0, 146, 10], [0, 50, 156], [0, 1, 1, 0]])
    assert.equal(door(...args).readUInt32LE(20), 1);
assert.equal(call(8, DRIVE, 0, {}, {10: top}).readUInt32LE(20), 2);
assert.equal(call(7, DRIVE | 16, 0, {}, {4: 80, 5: 50}).readUInt32LE(20), 1);
assert.equal(call(7, DRIVE | 16 | 32, 0, {}, {4: 80, 5: 50}).readUInt32LE(20), 2);
assert.equal(call(7, DRIVE | 16, 0, {}, {4: 49, 5: 50}).readUInt32LE(20), 0);

function panel(expected) {
    const b = call(16, DRIVE, 0, {3: 5000, 5: 5000}, {4: 9999});
    const labels = [];
    assert.ok(b.readUInt32LE(8) <= 12);
    for (let i = 0; i < b.readUInt32LE(8); ++i) {
        const base = 12 + i * 52;
        const [op, x, y, w, h] = [0, 4, 8, 12, 16].map(k => b.readInt32LE(base + k));
        const label = text(b, base + 28, 24);
        const right = x + (op === 3 ? h * label.length : w);
        const bottom = y + h + (op === 3 ? 3 : 0);
        assert.ok(x >= 12 && right <= 588 && y >= 12 && bottom <= 430);
        if (op === 3) {
            for (const prev of labels)
                assert.ok(right <= prev.x || x >= prev.right || bottom <= prev.y || y >= prev.bottom);
            labels.push({label, x, y, right, bottom});
        }
    }
    assert.deepEqual(labels.map(item => item.label), ["9999 km/h", expected, "5000/5000 HP"]);
}

function pose(dt, flags, kmh) {
    // ModelPose carries panel data while seated. A parked frame has no
    // velocity, steering or pedal fields, even during a rolling exit.
    const b = flags === DRIVE ? call(22, flags, dt, {3: 100, 5: 100}, {4: kmh}) : call(22, flags, dt);
    assert.equal(b.readUInt32LE(8), nodes.length);
    return nodes.map((node, i) => {
        const base = 12 + 44 * i;
        assert.equal(b.readUInt32LE(base), node);
        for (let j = 0; j < 3; ++j) {
            near(b.readFloatLE(base + 4 + 4 * j), pivots[i][j]);
            near(b.readFloatLE(base + 16 + 4 * j), axes[i][j]);
            near(b.readFloatLE(base + 32 + 4 * j), 0);
        }
        const angle = b.readFloatLE(base + 28);
        assert.ok(angle >= ranges[i][0] - .001 && angle <= ranges[i][1] + .001, parts[i]);
        return angle;
    });
}
function stationary() {
    assert.equal(call(9).readUInt32LE(20), 7);
    pose(1 / 60, PARK, 0).forEach(n => near(n, 0));
    panel("N");
}
function tick(hz, pedals, velocity, yaw, options = {}) {
    const dt = 1 / hz;
    const speeds = {6: limit, 8: options.forwardLimit || top, 9: back, 10: velocity};
    const driveRequest = pedals === FORWARD ? speeds[8] : pedals === REVERSE ? -back : 0;
    if (!options.parked) {
        const answer = call(3, DRIVE | CONTACT | pedals, dt, {},
            {...speeds, 4: Math.sign(-yaw), 5: 0, 7: 1});
        near(answer.readFloatLE(8), driveRequest, .001);
    }
    const flags = options.parked ? PARK : DRIVE | (driveRequest ? pedals : 0);
    for (let sub = 0; sub < (options.steps || 1); ++sub) {
        call(4, flags, dt / (options.steps || 1), {}, {
            ...speeds, 5: yaw, 11: ((options.parked ? 0 : driveRequest) - velocity) / dt,
            12: -150, 13: 240, 14: drive.accelerationMps2, 15: drive.brakeMps2
        });
    }
    return pose(dt, options.parked && !options.exiting ? PARK : DRIVE, options.kmh ?? Math.abs(velocity) * .036);
}
function checkTiming(hz, steps) {
    stationary();
    let a;
    for (let i = 0; i < hz / 10; ++i) a = tick(hz, FORWARD, top / 2, -limit, {steps});
    assert.ok(a[0] > 0 && a[0] < 34 && a[1] > 0 && a[1] < 120 && a[3] > 0 && a[3] < 12);
    return a;
}
const reference = checkTiming(60, 1);
for (const hz of [30, 60, 120]) {
    checkTiming(hz, 4).forEach((value, i) => near(value, reference[i], .1));
    stationary();
    const run = (pedals, velocity, yaw, options = {}) => {
        let last;
        for (let i = 0; i < hz; ++i) last = tick(hz, pedals, velocity, yaw, options);
        return last;
    };
    const forward = run(FORWARD, top / 2, -limit);
    panel("D");
    near(forward[0], 34);
    near(forward[1], 120, .02);
    near(forward[3], 12);
    near(forward[4], 0);
    near(forward[5], -10);
    const coast = run(0, top / 2, limit);
    panel("D");
    near(coast[0], -34);
    near(coast[3], 0);
    assert.ok(coast[2] < forward[2] - 30);
    const slowing = run(REVERSE, top / 4, 0);
    panel("D");
    near(slowing[3], 0);
    near(slowing[4], 8);
    const reverse = run(REVERSE, -back, 0);
    panel("R");
    near(reverse[1], 240 * Math.min(1, back / top), .02);
    near(reverse[3], 12);
    near(reverse[4], 0);
    near(reverse[5], 8);
    const stop = run(FORWARD | REVERSE, 0, 0);
    near(stop[3], 0);
    near(stop[4], 8);
    const configured = run(FORWARD, 300, 0, {forwardLimit: 2000, kmh: 36});
    near(configured[1], 120, .02); // Actual planar speed, independent of signed traction speed.
    const exit = run(0, top / 2, -limit, {parked: true, exiting: true});
    panel("N");
    for (const i of [0, 3, 4, 5]) near(exit[i], 0);
    const rolling = run(0, top / 3, 0, {parked: true});
    near(rolling[1], 80, .02);
    const stopped = run(0, 0, 0, {parked: true});
    stopped.forEach(v => near(v, 0, .02));
}
mod.exports.sly_mod_shutdown();
console.log("PASS GT bindings, menu, ingress, egress, water, HUD and six motion channels at 30/60/120 Hz");
