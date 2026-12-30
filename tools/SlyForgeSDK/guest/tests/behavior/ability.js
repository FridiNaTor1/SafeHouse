// node ability.js path/to/main.wasm
// Execute the unmodified Survey Jetpack artifact with a minimal frame provider.
const fs = require("node:fs");
const assert = require("node:assert/strict");
const wasm = new WebAssembly.Module(fs.readFileSync(process.argv[2]));
let input, reply;
const guest = new WebAssembly.Instance(wasm, {sly: {
    sly_mod_read_frame(ptr, bytes) {
        assert.equal(bytes, 64);
        new Uint8Array(guest.memory.buffer, ptr, bytes).set(input);
        return 0;
    },
    sly_mod_submit_frame(ptr, bytes) {
        assert.equal(reply, undefined);
        reply = Buffer.from(new Uint8Array(guest.memory.buffer, ptr, bytes));
        return 0;
    },
}}).exports;
assert.equal(guest.sly_mod_init(), 0);

function tick(phase, options = {}) {
    const {active = 0, grounded = 0, hot = 0, fuel = 80, heat = 0, context = 0,
           jumpState = -1, velocity = 0, dt = 0, kind = 1} = options;
    input = Buffer.alloc(64);
    [kind, phase, active, grounded, hot].forEach((value,i) => input.writeUInt32LE(value, 4*i));
    [fuel, heat, 80, 30, 26, 52, 45, velocity, -980, 1200, 650]
        .forEach((value,i) => input.writeFloatLE(value, 20 + 4*i));
    if (phase !== 1) {
        input.writeUInt32LE(context, 32);
        input.writeInt32LE(jumpState, 36);
    }
    reply = undefined;
    guest.sly_mod_update(dt);
    if (reply) assert.deepEqual(reply.subarray(0,8), input.subarray(0,8));
    return reply;
}

const flags = (phase, options) => tick(phase, options).readUInt32LE(8);
assert.equal(flags(10), 1);                              // Normal menu, no forced slot.
assert.equal(flags(10, {active:1, context:768}), 770);  // Test World L1 + style + camera.
assert.equal(tick(18).length, 460);
assert.equal(tick(19).length, 40);
assert.equal(tick(16, {context:192}).length, 636);
const standing = {grounded:1, context:2};
assert.equal(flags(12, standing), 1);
assert.equal(flags(12, {...standing, hot:1}), 0);
assert.equal(flags(12, {...standing, fuel:0}), 0);
assert.equal(flags(12, {...standing, active:1}), 0);
assert.equal(flags(13, standing), 15);                   // Allow + jump + follow + audio.
assert.equal(flags(13, {context:1, jumpState:2}), 13);  // Already in the air.
assert.equal(flags(14, {hot:1, context:32}), 32);
assert.equal(flags(14), 16);
const burn = tick(1, {dt:2, active:1});
assert.equal(burn.readUInt32LE(8), 1);
assert.equal(burn.readFloatLE(12), 20);
assert.equal(burn.readFloatLE(16), 100);
const cool = tick(1, {dt:2, hot:1, fuel:20, heat:100});
assert.equal(cool.readUInt32LE(8), 0);
assert.equal(cool.readFloatLE(12), 20);
assert.equal(cool.readFloatLE(16), 10);
assert.equal(tick(1, {dt:2, grounded:1, fuel:20}).readFloatLE(12), 72);
const lift = tick(15, {dt:0.5, velocity:0});
assert.equal(lift.readUInt32LE(8), 64);
assert.equal(lift.readFloatLE(20), 650);
assert.equal(tick(15, {dt:-1}), undefined);
assert.equal(tick(13, {kind:2}), undefined);
assert.equal(tick(99), undefined);
guest.sly_mod_shutdown();
console.log("PASS Survey Jetpack registration, flight, resources, HUD and invalid requests");
