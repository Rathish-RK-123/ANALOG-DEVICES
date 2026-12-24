# DosaDrive • prototype A

Open **Workshop.pdf** for 14 dimensioned drawing, assembly and commissioning sheets. Open **STEP/00_DosaDrive.step** for the nested 91-solid CAD model. All coordinates and STL sizes are in millimetres. This release covers the head, roller cassette and reducer only. It has not been built or tested with fluid.

## Choose files for fabrication

- The three numbered STEP files share the same origin. Import at identity if bringing them together manually. Exploded/ contains separate STEP presentations with translated components. Do not use exploded locations as assembly positions.
- BOM.csv has one row per instance, with volumes in cubic millimetres and mesh triangle counts. Bearing rings, threads and insert knurls use simplified envelopes. See sheet 12 for purchasing quantities. The motor and deformable hose are reference interfaces, excluded from the solid count.
- Print one copy per filename across the three STL folders except the optional jaws. Choose just one H03U and H03L pair with the same gap marking. For the reference build use 4.0, for **23 prints total**. H02 has cold insert pilots. STEP and BOM reflect the installed hardware. STL files are already oriented, bed origin shifted. In the BOM, orient indicates which CAD axis is up during printing.
- The two hose ends are accessible from the right. Service the collars from the front. Route an unbroken 10 ID × 15 OD hose as on sheet 03. Ease the transitions at the seam and clamp mouths. Measure hose grip, tube recovery and closure before use.

## Engineering decisions relative to the design report

- The 29 cavity plus two 5 webs make a 39 stack. The report allocates this same space to 48 pins. The new 50-deep chamber keeps the 48 pins in blind end bosses with 0.30 nominal housing clearance per boss. Z0 is the bridge front face. Z33 is the tube midplane. The bulkhead ends at Z66 and the motor mounts at Z118. The report's external envelope is therefore superseded.
- The nominal 195° land has a 0.20 central service split and two straight 15° tangent ramps. Both jaws swing on a common hinge. Pivoting a fixed circular jaw alone cannot change the gap uniformly around its arc. Matched printed radii provide seven settings from 2.2 to 5.5. Eccentric sleeves give small alignment corrections only. There is no continuous full-range screw adjustment. Use the M6 locks with sleeves neutral first. Do not use minimum clearance as a default for the reference hose.
- The 45 and 14 gears couple by a printed hex, making both printable on a flat face. Transverse module fixes the requested centres. The assumed transverse pressure angle is 25°, independent of the specified 25° helix. The 42 gear uses the rotor shaft directly. The 15 pinion expects a 5 shaft projecting about 24 from the mounting face, with a 0.5-deep flat. Check the actual motor.
- All 12 bearings are 608ZZ units. Two main bearings and the front intermediate seat belong in H02/H01 as shown. The dry cover carries the rear intermediate seat. The bulkhead separates the zones mechanically. It cannot seal a rupture at the shaft. Keep prints and hardware outside the food path.

## Checks and limits

The checks folder contains the imported STEP and STL results, gear sampling and jaw tests. In clearances.txt the two spindle contacts are mesh chord artefacts, in cubic millimetres. Exact solid intersections in verification.txt are zero. Opening rows list any interference at each angle after latch screws and cams are released. Gear sampling used 25 meshed solid positions per pair plus planar checks over a tooth cycle. Radial and tangent checks use 0.025 tessellation allowance. These checks do not establish strength, torque, wear life, pressure capacity, print accuracy, sanitation or complete tube closure.

## Regenerating the files

Source is included for editing. The supplied files need no build step. To regenerate in a working copy on Linux, use Python 3.14 with the packages in source/requirements.txt, a C++ compiler named g++ and DejaVu fonts under /usr/share/fonts/truetype/dejavu. Run `bash source/build.sh` from the package directory. This overwrites generated outputs and prints the temporary folder location. The larger loft and STEP jobs can take several minutes. Review the checks again after edits. Drawing annotations, assembly notes and the fit schedule are authored separately in source/manual.py and require corresponding updates if geometry changes.
