# Modular builds

Call `lu::modular::assemble(client, "1:4713+1:4714+1:4715")` with a trusted unpacked client
or its res directory. The native assemblyPartLOTs value can include the inventory string's
outer `0:` prefix. Slot identity comes from ModuleComponent, independent of input order.

The reader visits ComponentsRegistry, ModuleComponent, RenderComponent and ModularBuildComponent
directly in cdclient.fdb. It requires a complete rocket or car. Incompatible layouts for one
build type are rejected because the saved value has no station ID. NIF paths resolve beneath
the effective resource root. Component connections match named nodes at the highest LOD.
A missing parent node uses its module XML translation. A missing child node means its origin.

The assembled instances retain their parsed NIF, slot, LOT and offset. Replace the NIF root
placement while preserving scale. Add the instance offset in assembly space, then apply
the common station rotation once. Camera and icon presentation belong to the consumer.
Run `test_modular` with an optional unpacked client path for a classic rocket check.
