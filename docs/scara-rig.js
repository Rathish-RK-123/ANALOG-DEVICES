import { Group, MeshStandardMaterial } from './vendor/scara-three.js';
import { axes, groups } from './scara-joints.js';

// Display finishes distinguish the assemblies on the single-material STEP export.
function finishes() {
  const materials = new Map();
  function finish(ids, color, metalness = 0.22, roughness = 0.42) {
    const material = new MeshStandardMaterial({ color, metalness, roughness });
    for (const id of ids) materials.set(id, material);
  }
  finish([6, 7, 33, 35, 36, 56, 57, 58, 76, 77], 0x244051);
  finish([34, 37, 38, 72, 75], 0x197568);
  finish([39, 40, 73, 74], 0x359989);
  finish([3, 5, 27, 28, 29], 0xc77633, 0.35);
  finish([8, 9, 10, 11, 20, 21, 22, 23, 24, 47, 48, 49, 50], 0x273036);
  finish([4, 51, 52, 53, 54, 55], 0xc5d1d9, 0.55, 0.26);
  return materials;
}

export function rigAssembly(model) {
  const parts = new Map();
  model.traverse(node => {
    const match = node.userData.name?.match(/\[NAUO(\d+)\]$/);
    if (match) parts.set(Number(match[1]), node);
  });
  for (let id = 1; id <= 82; id++) {
    if (!parts.has(id)) throw new Error('Missing STEP occurrence NAUO' + id);
  }
  const palette = finishes();
  for (const [id, node] of parts) {
    if (node.isMesh && palette.has(id)) node.material = palette.get(id);
    // Omit enclosed bearings, pulleys and fasteners from the shadow pass.
    node.castShadow = palette.has(id) && (id < 20 || id >= 33);
  }

  // Work in the model's original metre frame. attach() retains every world
  // transform while inserting the pivots, including the entire tool subtree.
  function pivot(name, parent, x, parentX) {
    const joint = new Group();
    joint.name = name;
    joint.position.x = (x - parentX) / 1000;
    parent.add(joint);
    return joint;
  }

  const shoulder = pivot('J1', model, axes.shoulder, 0);
  shoulder.position.z = axes.z / 1000;
  const carriage = pivot('Vertical slide', shoulder, axes.shoulder, axes.shoulder);
  const elbow = pivot('J2', carriage, axes.elbow, axes.shoulder);
  const wrist = pivot('J3', elbow, axes.wrist, axes.elbow);
  // J3 has no independent command in the three-axis cycle.
  const joints = { shoulder, carriage, elbow, wrist };
  // Each robot part and the complete head must belong to exactly one set.
  const pending = new Set([...parts.get(1).children, parts.get(2)]);
  if (Object.values(groups).flat().some(id => !pending.delete(parts.get(id))) || pending.size) {
    throw new Error('Unexpected SCARA component grouping');
  }
  for (const [name, joint] of Object.entries(joints)) {
    for (const id of groups[name]) joint.attach(parts.get(id));
  }
  return ({ shoulder: angle, elbow: bend, drop }) => {
    shoulder.rotation.y = angle;
    elbow.rotation.y = bend;
    carriage.position.y = -drop / 1000;
  };
}
