// node coupe-motion.js <canal-coupe.wasm>
// Exercise the distributed WASM directly. The integration replay separately
// checks that the game's steering and traction callbacks supply these fields.
const fs = require("node:fs");
const assert = require("node:assert/strict");
const moduleBytes = fs.readFileSync(process.argv[2] || "canal-coupe.wasm");
const input = Buffer.alloc(76);
let reply;
const mod = new WebAssembly.Instance(new WebAssembly.Module(moduleBytes), { sly: {
    sly_mod_read_frame(ptr, bytes) {
        assert.equal(bytes, input.length);
        new Uint8Array(mod.exports.memory.buffer, ptr, bytes).set(input);
        return 0;
    },
    sly_mod_submit_frame(ptr, bytes) {
        assert.equal(bytes, 28);
        assert.equal(reply, undefined);
        reply = Buffer.from(new Uint8Array(mod.exports.memory.buffer, ptr, bytes));
        return 0;
    }
}});
const forward = 1, reverse = 2, contact = 4, driving = 8, parked = 64;
function frame(phase, flags, speed, dt, axis = 0, steer = 0, correction = 0) {
    input.fill(0);
    input.writeUInt32LE(2, 0);
    input.writeUInt32LE(phase, 4);
    input.writeUInt32LE(flags, 8);
    input.writeInt32LE(100, 12);
    const values = [axis, steer, .35, 1, 1111, 500, speed, correction, -150, 240, 12, 18];
    values.forEach((v, i) => input.writeFloatLE(v, 16 + 4*i));
    reply = undefined;
    mod.exports.sly_mod_update(dt);
    assert.ok(reply);
    assert.equal(reply.readUInt32LE(0), 2);
    assert.equal(reply.readUInt32LE(4), phase);
    return reply;
}

function rollout(hz, start) {
    const dt = 1/hz;
    let speed = start, distance = 0, afterOneSecond;
    frame(4, driving, speed, dt);
    for (let i=0; i<8*hz; ++i) {
        const accel = frame(4, parked, speed, dt, 0, 0, -speed/dt).readFloatLE(16);
        assert.ok(Math.abs(accel) <= (Math.abs(speed) > 15 ? 281 : 1800));
        speed += dt*accel;
        distance += speed*dt;
        assert.ok(speed*Math.sign(start) >= -.001);
        if (i+1 === hz) afterOneSecond = speed;
    }
    assert.ok(Math.abs(speed) < .001);
    assert.ok(afterOneSecond*Math.sign(start) > .40*Math.abs(start));
    return Math.abs(distance);
}
assert.equal(mod.exports.sly_mod_init(), 0);
const assertParkingBrake = () => assert.equal(frame(4, parked, 200, 1/60, 0, 0, -12000).readFloatLE(16), -1800);
assertParkingBrake();
for (const start of [1111, -500]) {
    const distances = [30, 60, 120].map(hz => rollout(hz, start));
    assertParkingBrake();
    assert.ok(Math.max(...distances) / Math.min(...distances) < 1.02);
    console.log("coast", start, "cm/s, stopping distances in cm", distances.map(Math.round));
}
const dt = 1/60;
const turn = (axis, speed) => frame(3, driving | contact, speed, dt, axis).readFloatLE(12);
assert.ok(Math.abs(turn(1, 0)) < .05 && turn(1, 0) < 0);
assert.equal(turn(-1, 0), -turn(1, 0));
assert.ok(Math.abs(turn(.04, 0)) === 0);
assert.ok(Math.abs(frame(3, driving, 0, dt, 1, .17).readFloatLE(12) - .17) < .00001);
const fullLock = speed => Math.abs(frame(3, driving | contact, speed, .5, 1).readFloatLE(12));
assert.ok(fullLock(1100) < fullLock(0));
assert.ok(frame(4, driving | forward, 900, dt, 0, 0, 8000).readFloatLE(16)
          < frame(4, driving | forward, 0, dt, 0, 0, 8000).readFloatLE(16));
assert.equal(frame(4, driving | reverse, 900, dt, 0, 0, -8000).readFloatLE(16), -1800);
// A stationary chassis can still report tiny downhill wheel velocity.
assert.ok(frame(4, driving | forward, -.2, dt, 0, 0, 8000).readFloatLE(16) > 1100);
assert.ok(frame(4, driving | reverse, .2, dt, 0, 0, -8000).readFloatLE(16) < -1100);
assert.ok(Math.abs(frame(4, driving | reverse, 10, dt, 0, 0, -8000).readFloatLE(16) + 600) < .001);
assert.equal(frame(4, 0, 900, dt, 0, 0, -8000).readFloatLE(16), -1800);
assert.equal(frame(8, driving, 900, 0).readInt32LE(20) & 2, 2);
assert.equal(frame(8, parked, 900, 0).readInt32LE(20) & 2, 0);
assert.equal(frame(8, parked, -50, 0).readInt32LE(20) & 2, 2);
mod.exports.sly_mod_shutdown();
console.log("PASS moving exit, reverse, brake, speed-sensitive steering, boarding and legacy frames");

// The guest receives the guard's health, never an address or actor identifier.
const canKnockOut = 128;
function impact(phase, flags, kmh, hp = 100, multiplier = 1.5) {
    input.fill(0);
    input.writeUInt32LE(2);
    input.writeUInt32LE(phase, 4);
    input.writeUInt32LE(flags, 8);
    input.writeInt32LE(hp, 12);
    input.writeFloatLE(kmh, 64);
    input.writeFloatLE(16, 68);
    input.writeFloatLE(multiplier, 72);
    reply = undefined;
    mod.exports.sly_mod_update(0);
    assert.ok(reply);
    assert.equal(reply.readUInt32LE(4), phase);
    return reply.readInt32LE(20);
}
assert.equal(impact(6, driving | canKnockOut, 16), 0);
assert.equal(impact(6, driving | canKnockOut, 9.7), 0);
assert.equal(impact(6, driving | canKnockOut, 35.9), 100);
assert.equal(impact(6, driving | canKnockOut, 17, 47), 47);
assert.equal(impact(6, driving | canKnockOut, 30, 55, 0), 0);
assert.equal(impact(6, driving, 36), 30); // Normal damage to other actors.
assert.equal(impact(5, driving | canKnockOut, 36), 30); // Chassis damage.
console.log("Guest guard impact and chassis damage passed");
