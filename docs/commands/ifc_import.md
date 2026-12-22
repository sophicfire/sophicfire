# ImportIfc

Reads an IFC (`.ifc`) file into the model.

- Building elements with a readable shape come in as meshes: tessellation, faceted breps, extruded profiles and mapped items.
- Units follow the file. A millimetre file keeps millimetre coordinates in a millimetre model; a different unit is scaled, and the command line says so.
- The product name becomes the object's name. `IfcType` and `IfcDescription` are kept as user text, so `ExportIfc` can write them again.
- Spatial structure objects (Project, Site, Building, Storey) are not added as geometry.

File > Import IFC..., or type `ImportIfc` and the file's whole path. Import also accepts a `.ifc` ending.
