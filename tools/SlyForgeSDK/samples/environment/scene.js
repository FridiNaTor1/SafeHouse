import {
  BoxGeometry, CylinderGeometry, DodecahedronGeometry, Group, Mesh, MeshStandardMaterial, PointLight,
  Vector3, BufferGeometry, Line, LineBasicMaterial
} from "three";

const surface = (color, roughness = 0.9) => new MeshStandardMaterial({ color, roughness });
const warm = new MeshStandardMaterial({ color: "#ffe2a1", emissive: "#ff973e", emissiveIntensity: 2.0, roughness: 0.36 });
const beaconGlass = new MeshStandardMaterial({ color: "#ffedc6", emissive: "#ffb154", emissiveIntensity: 3.2, roughness: 0.28 });
const seaGlass = new MeshStandardMaterial({ color: "#78d8c6", emissive: "#18bca4", emissiveIntensity: 0.68, roughness: 0.29 });
const stone = surface("#7c6a93");
const trim = surface("#413852");
const wood = surface("#433447");
const oak = surface("#655066");
const iron = surface("#302645", 0.44);
const rockVariants = ["#313445", "#3b3654", "#473852", "#35394d", "#554460"].map(color => surface(color));
const cube = new BoxGeometry();
const roughStone = new DodecahedronGeometry(1, 0);

function box(parent, material, x, y, z, width, height, depth) {
  const mesh = new Mesh(cube, material);
  mesh.position.set(x, y, z);
  mesh.scale.set(width, height, depth);
  parent.add(mesh);
  return mesh;
}

function cylinder(parent, material, x, y, z, upper, lower, height, sides = 8) {
  const mesh = new Mesh(new CylinderGeometry(upper, lower, height, sides), material);
  mesh.position.set(x, y, z);
  parent.add(mesh);
  return mesh;
}

function lantern(parent, x, z, y, bulb, strength = 7) {
  cylinder(parent, iron, x, y + 0.82, z, 0.055, 0.09, 1.64);
  box(parent, iron, x, y + 1.7, z, 0.31, 0.08, 0.31);
  box(parent, bulb, x, y + 1.91, z, 0.25, 0.34, 0.25);
  cylinder(parent, iron, x, y + 2.15, z, 0.0, 0.24, 0.22, 4).rotation.y = Math.PI / 4;
  const light = new PointLight(bulb === seaGlass ? "#6bedde" : "#ffad56", strength, 9.0, 2);
  light.position.set(x, y + 1.83, z);
  parent.add(light);
}

function rockShelf(parent, centerX, centerZ, spreadX, spreadZ, seed, softness = 1) {
  const sample = () => {
    seed = (1664525 * seed + 1013904223) >>> 0;
    return seed / 4294967296;
  };
  for (let index = 0; index < 19; index++) {
    const stone = new Mesh(roughStone, rockVariants[index % rockVariants.length]);
    const x = centerX + (sample() - 0.5) * spreadX;
    const z = centerZ + (sample() - 0.5) * spreadZ;
    stone.position.set(x, 0.20 + sample() * 0.39, z);
    stone.rotation.set(sample() * 0.42, sample() * 6.28, sample() * 0.32);
    stone.scale.set(0.75 + sample() * 1.7, (0.55 + sample() * 1.1) * softness, 0.8 + sample() * 1.3);
    parent.add(stone);
  }
}

function warehouse(parent, x, z, width, height, depth, wallShade) {
  const building = new Group();
  building.position.set(x, 0.49, z);
  parent.add(building);
  box(building, surface(wallShade), 0, height / 2, 0, width, height, depth);
  const roof = cylinder(building, trim, 0, height + 0.45, 0, 0.01, width * 0.78, 0.9, 4);
  roof.rotation.y = Math.PI / 4;
  roof.scale.z = depth / width;
  box(building, iron, 0, height - 0.02, 0, width + 0.12, 0.12, depth + 0.12);
  for (const windowX of [-width * 0.27, width * 0.27]) {
    box(building, trim, windowX, height * 0.58, depth / 2 + 0.025, 0.43, 0.69, 0.08);
    box(building, warm, windowX, height * 0.58, depth / 2 + 0.074, 0.31, 0.53, 0.025);
    box(building, iron, windowX, height * 0.58, depth / 2 + 0.093, 0.05, 0.56, 0.032);
  }
}

function tower(scene, x, z) {
  const group = new Group();
  group.position.set(x, 0.06, z);
  scene.add(group);
  cylinder(group, stone, 0, 0.65, 0, 2.38, 2.62, 1.3);
  cylinder(group, trim, 0, 1.26, 0, 2.5, 2.5, 0.15);
  cylinder(group, stone, 0, 3.63, 0, 0.94, 1.28, 4.72);
  for (const y of [2.41, 4.33, 5.81]) cylinder(group, trim, 0, y, 0, 1.16, 1.17, 0.12);
  box(group, trim, 0, 2.1, 1.09, 0.56, 1.3, 0.14);
  box(group, warm, 0, 3.34, 1.06, 0.26, 0.63, 0.13);
  box(group, warm, 0, 4.89, 0.97, 0.25, 0.55, 0.12);
  cylinder(group, iron, 0, 6.01, 0, 1.38, 1.06, 0.32);
  cylinder(group, beaconGlass, 0, 6.76, 0, 0.72, 0.80, 1.21, 12);
  for (let index = 0; index < 8; index++) {
    const angle = index * Math.PI / 4;
    cylinder(group, iron, Math.cos(angle) * 0.77, 6.75, Math.sin(angle) * 0.77, 0.048, 0.06, 1.24);
  }
  cylinder(group, iron, 0, 7.68, 0, 0.02, 1.02, 0.92);
  cylinder(group, seaGlass, 0, 8.19, 0, 0.055, 0.11, 0.35);
  const light = new PointLight("#ffb05f", 18, 19, 2);
  light.position.set(0, 6.8, 0.62);
  group.add(light);
  lantern(group, -1.61, 0.55, 1.34, warm, 6);
  return new Vector3(x, 6.82, z + 0.58);
}

function pier(scene) {
  const centerX = -2.25;
  const width = 2.6;
  for (let index = 0; index < 33; index++) {
    const z = -0.7 + index * 0.35;
    box(scene, index % 4 === 0 ? oak : wood, centerX, 0.63, z, width, 0.15, 0.33);
  }
  for (let index = 0; index < 8; index++) {
    const z = -0.7 + index * 1.53;
    for (const x of [centerX - 1.21, centerX + 1.21]) {
      cylinder(scene, trim, x, 0.39, z, 0.086, 0.14, 1.4);
    }
  }
  lantern(scene, centerX - 1.15, 7.75, 0.69, warm, 10);
  lantern(scene, centerX + 1.0, 2.0, 0.69, seaGlass, 6);
  cylinder(scene, oak, centerX - 0.52, 0.99, 6.23, 0.24, 0.22, 0.57, 9);
  box(scene, oak, centerX + 0.52, 0.92, 4.21, 0.48, 0.44, 0.48).rotation.y = 0.2;
}

function arcBridge(scene, x, z) {
  for (let index = -12; index <= 12; index++) {
    const step = index / 12;
    const height = 0.58 + (1 - step * step) * 1.36;
    const p = x + index * 0.55;
    box(scene, stone, p, height, z, 0.57, 0.31, 1.46).rotation.z = -step * 0.23;
    box(scene, trim, p, height + 0.27, z + 0.64, 0.58, 0.12, 0.14).rotation.z = -step * 0.23;
    box(scene, trim, p, height + 0.27, z - 0.64, 0.58, 0.12, 0.14).rotation.z = -step * 0.23;
  }
  for (const p of [x - 6.23, x + 6.23]) box(scene, trim, p, 0.44, z, 1.04, 1.0, 1.85);
}

export function makeHarbor(scene) {
  rockShelf(scene, 7.4, -10.2, 6.7, 5.9, 19);
  rockShelf(scene, -13.1, -22.4, 9.8, 6.8, 48, 0.65);
  rockShelf(scene, -19.3, -44.0, 21.6, 8.0, 68, 1.2);
  rockShelf(scene, 14.7, -54.5, 28, 8.7, 107, 1.45);
  warehouse(scene, -12.9, -19.9, 2.8, 2.6, 2.1, "#755770");
  warehouse(scene, -17.7, -23.2, 3.4, 3.56, 2.6, "#514465");
  warehouse(scene, -10.1, -24.2, 2.3, 2.92, 2.1, "#796077");
  warehouse(scene, -14.4, -35.2, 3.1, 3.7, 2.4, "#53435c");
  arcBridge(scene, -7.5, -24.2);
  pier(scene);
  return tower(scene, 7.8, -9.56);
}

export function makeLightning(scene) {
  const material = new LineBasicMaterial({ color: "#d5d8ff", transparent: true, opacity: 0 });
  const group = new Group();
  group.position.set(-11, 3, -39);
  const bolt = [[-9, 17], [-6.1, 14.2], [-8.0, 11.6], [-3.6, 9.2], [-5.0, 6.2], [-1.4, 4.6], [-2.4, 1.55], [0.0, 0.2]];
  const forks = [bolt, [[-3.6, 9.2], [0, 7.5], [2.2, 7.8], [5.4, 5.0]], [[-8.0, 11.6], [-10.2, 8.5], [-9.6, 6.1]]];
  for (const branch of forks) {
    const points = branch.map(([x, y]) => new Vector3(x, y, 0));
    group.add(new Line(new BufferGeometry().setFromPoints(points), material));
  }
  group.visible = false;
  scene.add(group);
  return { group, material };
}
