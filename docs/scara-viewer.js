import {
  ACESFilmicToneMapping, Box3, Color, DirectionalLight, GLTFLoader,
  HemisphereLight, Mesh, MeshoptDecoder, OrbitControls, PerspectiveCamera,
  PCFShadowMap, PlaneGeometry, Scene, ShadowMaterial, Vector3, WebGLRenderer
} from './vendor/scara-three.js';
import { axes, setup } from './scara-joints.js';
import { rigAssembly } from './scara-rig.js';
import { createCycle } from './scara-animation.js';
import { createWorkSurface } from './scara-batter.js';
import { connectPlayback } from './scara-controls.js';

const viewer = document.querySelector('#scara-viewer');
const stage = viewer.querySelector('.cad-stage');
const status = stage.querySelector('.cad-status');
const buttons = [...viewer.querySelectorAll('[data-camera]')];

async function showAssembly() {
  const renderer = new WebGLRenderer({ antialias: true });
  renderer.setPixelRatio(Math.min(window.devicePixelRatio, 2));
  renderer.toneMapping = ACESFilmicToneMapping;
  renderer.shadowMap.enabled = true;
  renderer.shadowMap.type = PCFShadowMap;
  renderer.shadowMap.autoUpdate = false;
  renderer.shadowMap.needsUpdate = true;

  const scene = new Scene();
  scene.background = new Color(0xe9eff0);
  scene.add(new HemisphereLight(0xf4faff, 0xb9c3be, 2.05));

  const camera = new PerspectiveCamera(36, 1, 0.01, 20);
  const canvas = renderer.domElement;
  const controls = new OrbitControls(camera, canvas);
  controls.maxPolarAngle = Math.PI * 0.51;
  let model;

  try {
    const loader = new GLTFLoader().setMeshoptDecoder(MeshoptDecoder);
    ({ scene: model } = await loader.loadAsync(new URL('./assets/scara-assembly.glb', import.meta.url).href));
  } catch (error) {
    controls.dispose();
    renderer.dispose();
    throw error;
  }

  const bounds = new Box3().setFromObject(model, true);
  const size = bounds.getSize(new Vector3());
  const centre = bounds.getCenter(new Vector3());
  const radius = size.length() / 2;
  model.position.sub(centre);
  scene.add(model);
  const poseAssembly = rigAssembly(model);
  const drawBatter = createWorkSurface(scene, centre);

  const floor = new Mesh(
    new PlaneGeometry(12, 12),
    new ShadowMaterial({ color: 0x263e4a, opacity: 0.21 })
  );
  floor.rotation.x = -Math.PI / 2;
  floor.position.y = -size.y / 2;
  floor.receiveShadow = true;
  scene.add(floor);

  const key = new DirectionalLight(0xfff4e7, 2.4);
  key.position.set(-0.6, 1.1, 0.7);
  key.castShadow = true;
  key.shadow.mapSize.set(1024, 1024);
  Object.assign(key.shadow.camera, {
    left: -radius * 1.45, right: radius * 1.45,
    top: radius * 1.45, bottom: -radius * 1.45, near: 0.01, far: 4
  });
  key.shadow.camera.updateProjectionMatrix();
  key.shadow.normalBias = 0.001;
  key.shadow.bias = -0.0001;
  scene.add(key);

  const render = () => renderer.render(scene, camera);
  const viewDirection = new Vector3(0.35, 0.49, 1).normalize();
  const plate = new Vector3(axes.shoulder - setup.center.u, setup.plateY, axes.z + setup.center.v)
    .multiplyScalar(0.001).sub(centre);

  function resetView(close = false) {
    const distance = (close ? 0.14 : 0.89 * radius) * framingScale();
    if (close) {
      controls.target.copy(plate);
      controls.target.y += 0.045;
      camera.position.set(0.3, 0.92, 1).normalize();
    } else {
      controls.target.set(0, -0.018, 0.08);
      camera.position.copy(viewDirection);
    }
    camera.position.multiplyScalar(distance).add(controls.target);
    controls.update();
    render();
  }

  function framingScale() {
    const halfVertical = camera.fov * Math.PI / 360;
    const halfHorizontal = Math.atan(Math.tan(halfVertical) * camera.aspect);
    return 1 / Math.sin(Math.min(halfVertical, halfHorizontal));
  }

  function resize() {
    const { clientWidth: width, clientHeight: height } = stage;
    if (!width || !height) return;
    renderer.setSize(width, height, false);
    const before = framingScale();
    camera.aspect = width / height;
    camera.updateProjectionMatrix();
    zoom(framingScale() / before);
    render();
  }

  function zoom(factor) {
    const offset = camera.position.clone().sub(controls.target);
    const distance = Math.min(controls.maxDistance, Math.max(controls.minDistance, offset.length() * factor));
    camera.position.copy(controls.target).add(offset.setLength(distance));
    controls.update();
  }

  controls.minDistance = radius * 0.5;
  controls.maxDistance = radius * 10;
  controls.addEventListener('change', render);
  canvas.tabIndex = 0;
  canvas.setAttribute('aria-label', 'Interactive SolidWorks assembly');
  canvas.setAttribute('aria-describedby', 'cad-gestures');
  controls.listenToKeyEvents(canvas);
  stage.append(canvas);
  resize();
  resetView();
  new ResizeObserver(resize).observe(stage);

  const actions = {
    closer: () => zoom(0.8), farther: () => zoom(1.25),
    reset: () => resetView(), tool: () => resetView(true)
  };
  for (const button of buttons) {
    button.addEventListener('click', actions[button.dataset.camera]);
    button.disabled = false;
  }
  status.hidden = true;
  try {
    const cycle = createCycle();
    let previous;
    connectPlayback(viewer, cycle, state => {
      if (previous !== state.pose) {
        poseAssembly(state.pose);
        renderer.shadowMap.needsUpdate = true;
        previous = state.pose;
      }
      drawBatter(state);
      render();
    });
  } catch (error) {
    console.error(error);
    viewer.querySelector('.cycle-controls').textContent = 'Playback unavailable. Check CAD reach and clearances.';
  }
}

showAssembly().catch(error => {
  console.error('SCARA viewer could not start', error);
  status.textContent = 'The 3D view could not load. You can download the assembly below.';
}).finally(() => stage.setAttribute('aria-busy', 'false'));
