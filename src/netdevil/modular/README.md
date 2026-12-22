# Modular builds

Call `lu::modular::assemble(client, "1:4713+1:4714+1:4715")` with a trusted unpacked client
or its res directory. The native assemblyPartLOTs value can include the inventory string's
outer `0:` prefix. `+`, `;` and `,` all separate entries, and an entry may lack its `1:`.

Here a part's slot comes from ModuleComponent, whatever the input order. The client instead
puts the n-th LOT of the string into slot n (`0xcd4ed0`), so write LOTs in slot order.

The reader visits ComponentsRegistry, ModuleComponent, RenderComponent and ModularBuildComponent
directly in cdclient.fdb. It requires a complete rocket or car. Incompatible layouts for one
build type are rejected because the saved value has no station ID. NIF paths resolve beneath
the effective resource root.

As in the client (`AssembleNIF`, `0xc8c150`), a part's root is attached under the node of its
parent that the connection names; nodes of the part itself play no role. If the parent has no
such node, the client shows neither the part nor what hangs on it; those are listed in
`unattached`. One shipped module is like that: LOT 13274 has no `CP_A1`. The client leaves out
connections marked `optional="1"` (car wheels) unless its caller asks for them; `assemble`
always includes them.

The assembled instances retain their parsed NIF, slot, LOT and offset. Replace the NIF root
placement while preserving scale. (The client does that for the first part only and keeps the
root's own transform of the attached ones. Every shipped module's root has none, so it makes no
difference.) Apply the instance's `scale`, `basis` and `offset` in assembly space, then apply
the common station rotation once. Camera and icon presentation belong to the consumer.
Run `test_modular` with an optional unpacked client path for a classic rocket check.
