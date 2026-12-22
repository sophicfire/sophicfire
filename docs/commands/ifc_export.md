# ExportIfc

Writes the selected objects as IFC4 (`.ifc`).

- Units follow the document. A millimetre model keeps millimetre coordinates and declares `IFCSIUNIT(*,.LENGTHUNIT.,.MILLI.,.METRE.)`.
- The spatial tree is always Project → Site → Building → Storey. Products hang on the Storey.
- A block instance is one `IfcElementAssembly`. Nested block geometry is written into that assembly.
- User text `IfcName`, `IfcType` and `IfcDescription` become the product name, type and description. `IfcType` also chooses the IFC class when it names Wall, Column, Beam, Slab, Door, Window and the other building classes.
- Surfaces and polysurfaces are meshed at Quality (Coarse, Medium, Fine). Meshes go as they are.

File > Export IFC..., or type `ExportIfc` and the file's whole path. Export and ExportAll also accept a `.ifc` ending. ImportIfc reads such a file back as meshes.
