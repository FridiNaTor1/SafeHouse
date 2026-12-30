// Run the actual guest with a minimal, deterministic behavior.2 host.
import fs from 'node:fs/promises'
import path from 'node:path'
import assert from 'node:assert/strict'

const wasm = await fs.readFile(process.argv[2])
const source = path.join(process.argv[3], 'files/Gadgets/Definitions/astra-jetpack-pro')
const glb = await fs.readFile(path.join(source, 'Models/attachment.glb'))
const model = JSON.parse(glb.subarray(20, 20 + glb.readUInt32LE(12)))
assert.equal(model.nodes.length, 41)
assert.equal(model.animations, undefined)
assert.equal(model.buffers.length, 1)
assert.ok(glb.length <= 1 << 20)
assert.equal(model.images.length, 1)
assert.ok(model.images[0].bufferView >= 0)
const triangles = model.nodes.reduce((sum,node) => sum + model.meshes[node.mesh].primitives
  .reduce((n,p) => n + model.accessors[p.indices].count / 3, 0), 0)
assert.ok(triangles > 11576 && triangles <= 16384)
const settings = JSON.parse(await fs.readFile(path.join(source, 'ability.json')))
assert.equal(settings.attachment.joint, 61)

const frame = Buffer.alloc(64)
let result, submissions
const {instance} = await WebAssembly.instantiate(wasm, {sly:{
  sly_mod_read_frame(p, len) {
    assert.equal(len, 64)
    new Uint8Array(instance.exports.memory.buffer,p,len).set(frame)
    return 0
  },
  sly_mod_submit_frame(p, len) {
    result = Buffer.from(new Uint8Array(instance.exports.memory.buffer,p,len))
    submissions++
    return 0
  }
}})
function send(phase, active=1, ctx=0, dt=0) {
  frame.fill(0)
  frame.writeUInt32LE(1)
  frame.writeUInt32LE(phase, 4)
  frame.writeUInt32LE(active, 8)
  frame.writeUInt32LE(1,12)
  frame.writeFloatLE(60,20)
  frame.writeFloatLE(80,28)
  frame.writeUInt32LE(ctx,32)
  frame.writeFloatLE(-900,52)
  frame.writeFloatLE(1200,56)
  frame.writeFloatLE(650,60)
  result=null
  submissions=0
  instance.exports.sly_mod_update(dt)
  assert.equal(submissions,1)
  assert.equal(result.readUInt32LE(),1)
  assert.equal(result.readUInt32LE(4),phase)
  return result
}
const actions=b=>b.readUInt32LE(8)
const near=(x,y)=>assert(Math.abs(x-y)<0.0001, x+' != '+y)
const members = [10,17,18,19,20,21,28,29,30,31,32,33,34,35,36,37,38,39,40]
const pose=active=>send(22,active,0,1/60)
const pos=id=>12+44*members.indexOf(id)
assert.equal(instance.exports.sly_mod_init(),0)
assert.equal(actions(send(10,1,0xF00))&(2|256|2048),2306)
assert.equal(send(18).readUInt32LE(416),0x2392FFC0)
const thrust=send(15,1,0,1/60)
near(thrust.readFloatLE(12),29)
near(thrust.readFloatLE(16),.164*settings.attachment.scale*100)
assert.equal(actions(thrust),64)
const layout=send(21)
assert.equal(actions(layout),members.length)
assert.deepEqual(members.map((_,i)=>layout.readUInt32LE(12+i*4)),members)
for(let cycle=0;cycle<2;cycle++){
  assert.equal(actions(pose(0)),0)
  const travel=members.map(()=>[])
  for(let i=0;i<180;i++){
    const current=pose(1)
    assert.equal(actions(current),members.length)
    for (const [j,id] of members.entries()){
      assert.equal(current.readUInt32LE(pos(id)),id)
      for(let d=4;d<44;d+=4)assert(Number.isFinite(current.readFloatLE(pos(id)+d)))
      travel[j].push(current.readFloatLE(pos(id)+(id<33?28:36)))
    }
    for (const [lip,core] of [[19,33],[30,37]]){
      for (let layer=0;layer<4;layer++){
        near(current.readFloatLE(pos(lip)+28),current.readFloatLE(pos(core+layer)+28))
        for(let d=0;d<3;d++){
          near(current.readFloatLE(pos(lip)+16+d*4),current.readFloatLE(pos(core+layer)+16+d*4))
          near(current.readFloatLE(pos(lip)+32+d*4),current.readFloatLE(pos(core+layer)+32+d*4)+current.readFloatLE(pos(core+layer)+4+d*4))
        }
      }
    }
  }
  for(const id of [10,19,30,34,35,36,38,39,40]){
    const a=travel[members.indexOf(id)]
    assert(Math.max(...a)-Math.min(...a)>(id<33?2:.002),'stationary node '+id)
  }
  assert.equal(actions(pose(0)),0)
}
instance.exports.sly_mod_shutdown()
console.log('PASS',triangles,'triangles,',members.length,'moving nodes, 360 frames, two restarts')
