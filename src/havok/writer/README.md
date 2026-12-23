# HKX Writer

Serializes `ParseResult` back to Havok binary packfile format. It writes Havok 7.1.0, packfile version 7, only. It knows rigid bodies and shapes. A parsed file that also has constraints, actions, phantoms, saved motions, welding info, several triangle subparts, convex connectivity, a second hkpPhysicsData, a scene or anything else in its root container is refused, unless `WriteOptions::leaveOutTheRest` is set. To change a file and keep all of it, use `unified/`. Used by the NIF-to-HKX converter to generate collision files.
