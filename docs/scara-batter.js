import {
  CanvasTexture, CatmullRomCurve3, CylinderGeometry, Group, LatheGeometry,
  Mesh, MeshStandardMaterial, SRGBColorSpace, TubeGeometry, Vector2, Vector3
} from './vendor/scara-three.js';
import { axes, nozzle, recipe, setup } from './scara-joints.js';
import { forward, pathPoint } from './scara-kinematics.js';

// A fixed pattern keeps the pores still when the animation is paused or replayed.
function batterTexture() {
  const canvas = document.createElement('canvas');
  canvas.width = canvas.height = 512;
  const ctx = canvas.getContext('2d');
  const shade = ctx.createRadialGradient(256, 256, 0, 256, 256, 256);
  shade.addColorStop(0, '#fff2cb');
  shade.addColorStop(0.9, '#f8dea1');
  shade.addColorStop(1, '#d6984e');
  ctx.fillStyle = shade;
  ctx.fillRect(0, 0, 512, 512);
  let seed = 12;
  function random() {
    seed = (1664525 * seed + 1013904223) >>> 0;
    return seed / 4294967296;
  }
  ctx.fillStyle = 'rgba(147, 76, 21, .32)';
  for (let i = 0; i < 3100; i++) {
    ctx.beginPath();
    ctx.arc(512 * random(), 512 * random(), 0.4 + 2 * random(), 0, Math.PI * 2);
    ctx.fill();
  }
  const map = new CanvasTexture(canvas);
  map.colorSpace = SRGBColorSpace;
  return map;
}

export function createWorkSurface(scene, centre) {
  // All illustrative objects are siblings of the CAD, in mm about the plate.
  const table = new Group();
  const { center, plateY, plateRadius, film } = setup;
  table.position.set(axes.shoulder - center.u, plateY, axes.z + center.v)
    .multiplyScalar(0.001).sub(centre);
  table.scale.setScalar(0.001);
  scene.add(table);

  function add(geometry, options) {
    const mesh = new Mesh(geometry, new MeshStandardMaterial(options));
    table.add(mesh);
    return mesh;
  }
  const depth = plateY - 816.468;
  const profile = [
    [0, -depth], [plateRadius - 11, -depth], [plateRadius - 8, -depth + 3],
    [plateRadius - 8, -10], [plateRadius - 1, -8], [plateRadius, -6],
    [plateRadius, -1], [plateRadius - 1, 0], [0, 0]
  ];
  const tawa = add(new LatheGeometry(profile.map(([r, y]) => new Vector2(r, y)), 128),
    { color: 0x29333b, roughness: 0.65, metalness: 0.25 });
  tawa.receiveShadow = true;
  tawa.castShadow = true;
  const band = add(new CylinderGeometry(plateRadius - 7, plateRadius - 7, 2, 128),
    { color: 0xb67645, metalness: 0.4 });
  band.position.y = -13;

  const stream = add(new CylinderGeometry(2.8, 2.2, 1, 20), { color: 0xffebbd });
  const pool = add(new CylinderGeometry(0.98, 1, 1, 128),
    { map: batterTexture(), roughness: 0.76 });
  pool.receiveShadow = true;

  const points = Array.from({ length: 401 }, (_, i) => {
    const { u, v } = pathPoint(i / 400);
    return new Vector3(center.u - u, film - 0.55, v - center.v);
  });
  const curve = new CatmullRomCurve3(points);
  const trail = add(new TubeGeometry(curve, 400, 0.82, 8), { color: 0xe3b575 });
  trail.receiveShadow = true;
  const lengths = curve.getLengths(400);
  const totalLength = lengths.at(-1);

  return ({ pose, pour, press, spread }) => {
    const tip = forward(pose, nozzle);
    const fall = Math.min(1, pour / 0.035);
    const flow = Math.min(1, pour / 0.025, (1 - pour) / 0.04);
    stream.visible = flow > 0;
    if (stream.visible) {
      const length = tip.height * fall;
      stream.scale.set(flow, length, flow);
      stream.position.set(center.u - tip.u, tip.height - length / 2, tip.v - center.v);
    }

    const filled = Math.sqrt(Math.max(0, (pour - 0.035) / 0.965));
    pool.visible = filled > 0;
    const height = film + 5 * filled * (1 - press);
    const radius = Math.min(recipe.radius, Math.hypot(19 * filled + 8 * press,
      recipe.radius * spread ** recipe.exponent));
    pool.position.y = height / 2;
    pool.scale.set(radius, height, radius);

    // TubeGeometry distributes segments by arc length. Reveal only the track
    // already traversed by the cup, including when seeking backwards.
    trail.visible = spread > 0;
    if (trail.visible) {
      const length = lengths[Math.floor(400 * spread)];
      const segments = Math.floor(400 * length / totalLength);
      trail.geometry.setDrawRange(0, segments * 8 * 6);
    }
  };
}
