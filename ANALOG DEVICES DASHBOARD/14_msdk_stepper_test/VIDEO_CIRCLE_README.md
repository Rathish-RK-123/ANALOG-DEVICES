# Inverse-kinematics spiral motion

`main.c` follows `inverse_kinematics_visualization.html`: a five-turn outward
spiral centered at (161.22, 161.22) mm, growing to a 144 mm radius with a
1.5 pitch exponent. Link lengths are L1 = 228 mm and L2 = 144 mm. Each
waypoint uses the positive-elbow inverse-kinematics branch. The tool path
slows toward the outer edge, and base X and elbow Z receive interleaved STEP
pulses so both joints can move in the same time interval.

Before reset, **manually place the end effector at the spiral center** in the
positive-elbow configuration: approximately +8.18 degrees at the base and
+108.41 degrees at the elbow, measured using the HTML convention. The firmware
has no homing switch or encoder and cannot determine its actual starting pose.
It checks every planned point and then waits three seconds before moving. It
runs the spiral once and stops; vertical Y is not commanded.

Motor 1 base X: STEP P0.8 and DIR P0.9, GPIO Port 0 / JH1. Motor 3 elbow Z:
STEP P2.26 and DIR P2.27, GPIO Port 2 / JH5. Motor 2 vertical Y: STEP P2.28
and DIR P2.29, GPIO Port 2 / JH5; its pins are untouched. JH labels follow the
existing wiring notes; confirm the exact contacts against the EV kit schematic.

`X_PULSES_PER_OUTPUT_REV` and `Z_PULSES_PER_OUTPUT_REV` are both trial values
of 15,000. `BASE_HALF_PULSE_US` is 200 us, with a longer pulse interval near
the spiral edge. Measure actual output-shaft turns and adjust the calibration
before expecting the physical path to match the visualization. Verify the
mechanical joint limits and tool clearance before running the full path.

`main1.c` is the preserved backup. `project.mk` compiles only `main.c`.
The build output is `build/14_msdk_stepper_test.elf`.
