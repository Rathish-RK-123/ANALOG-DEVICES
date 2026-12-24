import { Vector3 } from "three";

// Occurrence sets from docs/scara-joints.js, matched against the dashboard GLB.
// STEP NAUO6..82 are glTF nodes 10..86. The three tool parts are nodes 87..89.
const base = [6,7,8,20,21,25,31,41,42,49,64,67,68,76,77];
const column = [9,12,13,14,15,16,17,18,19,29,33,35,36,47,51,52,53,54,55,56,58,69,78,79,80,81,82];
const slide = [10,22,24,26,30,37,38,43,44,45,46,48,57,59,60,61,65,70,71,72,75];
const forearm = [11,23,28,32,34,39,40,50,62,63,66,73,74];

export function prepareTwinRig(scene, associations) {
  const root = scene.getObjectByName("RobotRoot");
  const fixed = scene.getObjectByName("FixedBase");
  const jointX = scene.getObjectByName("JointX");
  const carriage = scene.getObjectByName("ZCarriage");
  const jointZ = scene.getObjectByName("JointZ");
  const head = scene.getObjectByName("EndEffector");
  const byIndex = new Map();
  const byName = new Map();
  scene.traverse(node => byName.set(node.name, node));
  for (const [source, association] of associations) {
    if (source.isMesh) byIndex.set(association.nodes, byName.get(source.name));
  }
  root.attach(jointX);
  jointX.attach(carriage);
  carriage.attach(scene.getObjectByName("FirstArm"));
  for (const [parent, ids] of [[fixed,base], [jointX,column], [carriage,slide], [jointZ,forearm], [head,[27]]]) {
    for (const id of ids) parent.attach(byIndex.get(id + 4));
  }
  const metresPerUnit = carriage.parent.getWorldScale(new Vector3()).y;
  return { jointX, jointZ, carriage, homeY: carriage.position.y, metresPerUnit };
}
