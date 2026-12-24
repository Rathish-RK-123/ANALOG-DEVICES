import test from "node:test";
import assert from "node:assert/strict";
import { readFile } from "node:fs/promises";
import { Vector3 } from "three";
import { GLTFLoader } from "three/examples/jsm/loaders/GLTFLoader.js";
import { prepareTwinRig } from "./twinRig.js";

test("all CAD parts retain their placements and the tool inherits a 35 mm carriage descent", async () => {
  const bytes = await readFile(new URL("../assets/dosa-robot-assembly.glb", import.meta.url));
  const model = await new GLTFLoader().parseAsync(bytes.buffer.slice(bytes.byteOffset, bytes.byteOffset + bytes.byteLength), "");
  const scene = model.scene.clone(true);
  scene.updateMatrixWorld(true);
  const meshes = [];
  scene.traverse(node => { if (node.isMesh) meshes.push([node, node.matrixWorld.clone()]); });
  assert.equal(meshes.length, 80);
  const rig = prepareTwinRig(scene, model.parser.associations);
  scene.updateMatrixWorld(true);
  for (const [node, matrix] of meshes) {
    assert.ok(matrix.elements.every((v, i) => Math.abs(v - node.matrixWorld.elements[i]) < 1e-8), node.name);
  }
  const cup = scene.getObjectByName("BIG_CUP");
  const pos = node => node.getWorldPosition(new Vector3());
  const before = pos(cup);
  rig.carriage.position.y -= 0.035 / rig.metresPerUnit;
  assert.ok(Math.abs(before.y - pos(cup).y - 0.035) < 1e-9);
  const elbow = pos(rig.jointZ);
  rig.jointX.rotation.y = 0.5;
  assert.ok(elbow.distanceTo(pos(rig.jointZ)) > 0.1);
  assert.ok(Math.abs(Math.hypot(pos(cup).x - pos(rig.jointZ).x, pos(cup).z - pos(rig.jointZ).z) - 0.1735) < 1e-5);
});
