# Structures that are not cells: networks and meshes

A design note, not a plan. Nothing here is scheduled. It records, while the choices are still cheap, how
abm-io could carry the structures around and between cells: the extracellular matrix, vessels, neurites,
bone, and the engineered scaffolds of prostheses and artificial organs. It states hypotheses, the evidence
each rests on, and what would decide between them, so that a later choice can be made on that evidence
rather than on what happens to be implemented first.

Two needs drive it, and neither is to be traded for the other:

- **Native matrix**, as in simulations of the central nervous system, of bone, and of the vessel wall: a
  structure that cells degrade, deposit and remodel, usually random rather than periodic, and mechanically
  nonlinear.
- **Engineered structure**, as in the design and validation of scaffolds, prostheses and artificial
  organs: periodic or graded lattices, designed rather than grown, whose growth by deposition or
  percolation a simulation is to follow and check.

## Two forms cover them

| Form | What it is | What it describes |
| --- | --- | --- |
| **Network** | Nodes with positions, and segments between two nodes, each with attributes (radius, material, cross-links, age) | Truss lattices; collagen and other fibre networks; vascular trees as centrelines; neurite arbors; trabecular skeletons |
| **Mesh** | Vertices, and cells of a given shape (triangle, tetrahedron, hexahedron…) listed by their vertices, with fields on vertices or cells | A tissue or organ domain as a continuum; the solid geometry of a scaffold; the lumen of a vessel |

Images stay what abm-io already plans them to be, continuum fields on a regular grid. The usual paths
from an image lead to the two forms above: a segmented image is skeletonised into a network of centrelines,
or meshed into a domain, and published pipelines do both from the same segmentation (Danilov et al.,
*Int. J. Numer. Meth. Biomed. Engng*, 2015, for vascular networks from contrast-enhanced CT; CGAL and VMTK
are among the open-source tools those pipelines use).

The two forms have the same shape in storage, which is why they belong together: a list of points, and a
list of elements referring to them by index, with n + 1 offsets where an element's number of points varies.
That is the layout abm-io already chose for variable-size fields (decision 13 of
[RATIONALE.md](RATIONALE.md)), and the one VTKHDF uses for cells.

## Tools, by family

A first survey, dated 12 December 2026, not an exhaustive one. A tool is listed for what it produces or
consumes, not as a recommendation; whatever is adopted passes the rules in *Using them dependably* below.

| Family | Tool | What it offers | Form |
| --- | --- | --- | --- |
| Design of engineered lattices | pyLatticeDSO (Cadart et al., *Comput. Phys. Commun.* 332, 110559, 2027; MIT) | Parametric truss lattices (graded, hybrid, trimmed to a surface); Timoshenko beam elements, a surrogate-accelerated domain decomposition, homogenization; gradient-based optimization. Linear elastic, small deformations, quasi-static, as its authors state. Design module from PyPI alone; simulation from conda-forge | Network; mesh on export |
| Matrix as agents in the simulator | PhysiMeSS (Noël et al., *GigaByte*, 2024), an add-on of PhysiCell | Fibres as cylindrical agents interacting with cells and with each other; part of the mechanics in 2D in its first release | Segments as agents |
| Continuum tissue mechanics | FEBio (Maas et al., *J. Biomech. Eng.* 134, 011005, 2012; MIT) | Nonlinear and multiphasic solid mechanics with fibre materials; a plugin framework meant, among other uses, for coupling with agent-based models | Mesh |
| Discrete networks inside a continuum | The non-affine fibre network solver (Mahutga, Barocas, Alford, *J. Mech. Behav. Biomed. Mater.* 144, 105967, 2023), a FEBio plugin; MuMFiM (arXiv:2306.09427), multiscale fibrous materials on parallel machines | A fibre network per integration point of a finite-element mesh | Mesh carrying networks |
| Networks from tissue | TopoGEN (Cardona, Peirlinck, Fereidoonnezhad, *J. Mech. Phys. Solids* 205, 106257, 2025); ToFiE (arXiv:2604.18230) | Generation of fibre networks matched to measured topology; reconstruction of 3D collagen networks from confocal images | Network |
| Unstructured-mesh infrastructure | MFEM; the PUMI components of SCOREC (FASTMath, ATPESC 2025) | High-order finite elements, mesh adaptation, partitioning, field transfer between meshes | Mesh |

The licence of each tool other than those marked is to be checked before any converter is written.

## Hypotheses for storing a network

**N1. Nodes as an agent type, segments as a relation.** Nodes get identifiers and positions like agents;
segments are an edge table (source node, target node, attributes), as `INTEGRATION.md` already specifies
for relations. Reuses everything that exists. Calls a node an agent, which it is not in any biological
sense, and gives segments no identity of their own.

**N2. Segments as an agent type, with their end nodes.** A segment carries its identifier and the
identifiers of its two nodes; nodes are a light type with a position. This is the choice PhysiMeSS made for
fibres, and it is the one that lets cells find, cut and lay down segments through the simulator's own
neighbour search. Costs one more type per network.

**N3. A structure kind in the schema, beside agent types.** Identifiers and tables as for agents, but
declared as a structure, so that a reader knows it is not a population. Cleanest to read; adds a kind to the
schema that every reader must know.

What decides between them, and is to be found out rather than assumed:

- **Whether cells change the structure during a run.** If they do, segments need identities that survive a
  resume and a move between processes (N2 or N3). If the structure is fixed, N1 or a mesh-like table is
  enough.
- **Whether a network crosses process boundaries.** A segment cut by a subdomain boundary needs an owner,
  as an agent has one. Networks large enough to partition bring the question meshes already face, where
  partitioners such as those of the Zoltan family are the established answer.
- **Size.** A scaffold of 10⁶ segments and a cortex of 10⁹ neurite segments do not want the same layout
  for the exchange.

## Hypotheses for storing a mesh

**M1. In the checkpoint, as tables.** Vertices, cells with their types, offsets and connectivity, fields
on vertices or cells; the same layout as above. Needed when the simulation changes the mesh (adaptation,
growth).

**M2. Outside the checkpoint, by reference.** A mesh the simulation does not change is recorded among the
run's dependencies by its content hash, as decision 11 of [RATIONALE.md](RATIONALE.md) records other
inputs, and stays in whatever format produced it. A resume with a different mesh stops, naming it.

Both may be needed: M2 for a fixed domain, M1 for a structure that grows.

## What this asks of visualization files

Nothing new in the format. VTKHDF, which abm-io plans to write for version 0.5.0, has types for polygonal
data and for unstructured grids besides image data; a network is polygonal data made of lines, and a mesh
is an unstructured grid. Writing them is work for milestone 4 once a simulator has such a structure, not a
change to the plan.

Lossy compression of fields on unstructured meshes has been shown, for instance by compressed sensing with
wavelets defined on the mesh, at ratios of 10 to 30 with little visible loss (Salloum et al.,
arXiv:1508.06314, 2015). It may be worth measuring for visualization files. It is excluded from checkpoints,
which keep full precision (decision 14).

## Coupling stays outside abm-io

abm-io saves, sends and shows; it does not run solvers together (`INTEGRATION.md`, *Scope*). Tools of
different families meet through files, in stages: a lattice is designed and written; a simulation reads it
as its initial structure and remodels it; its checkpoint goes back to a mechanics solver for evaluation.
When coupling in memory is needed, it belongs to a coupler. The design of one such coupler, PCMS of SCOREC,
states the principle worth keeping: each application is left unmodified except for access to its own data,
and converters translate to and from a common description, with coupling ranging from file-based to
parallel in memory (FASTMath, ATPESC 2025). abm-io's files would be the file-based end of that range.

## Using them dependably

1. **abm-io owns the description, and depends on no tool.** Networks and meshes, once decided, are
   specified in `INTEGRATION.md`, versioned and refused when malformed, like everything else there.
2. **A small reader and writer in Python, on h5py alone**, so that tools written in Python need no C++ to
   produce or consume the files. CI checks both directions: written in Python and read in C++, and the
   reverse.
3. **Converters live with the tool, or beside abm-io, each tested against a pinned version**, as `abm-gen`
   is tested against a pinned commit of BioDynaMo's fork. Only the parts of a tool a converter needs enter
   CI; a tool whose solver needs a heavy stack is converted without it.
4. **Provenance travels with the file.** The tool and version that produced a structure are recorded with
   the run's other dependencies.
5. **Work goes back upstream.** A converter is offered to the tool's authors, and a tool without tagged
   releases (pyLatticeDSO listed none on 11 December 2026) is pinned by commit or by its archived version.

## Open questions

- N1, N2 or N3, decided by the first simulation in which cells remodel a network.
- Whether nodes and segments are exchanged between processes like agents, and how a segment across a
  boundary is owned.
- Whether a mesh is ever changed by a simulation that abm-io serves, which decides whether M1 is needed at
  all.
- Which tool first gets a converter. pyLatticeDSO is the cheapest to try, since its design module installs
  from PyPI alone.

## References

- Cadart T, Hirschler T, Roth S, Demoly F, Lebaal N. pyLatticeDSO: a design, simulation, and optimization
  framework for truss lattice structures. *Comput. Phys. Commun.* 332, 110559 (2027).
  https://doi.org/10.1016/j.cpc.2026.110559
- Noël V, Ruscone M, Shuttleworth R, Macnamara CK. PhysiMeSS – a new PhysiCell addon for extracellular matrix
  modelling. *GigaByte* (2024). https://doi.org/10.46471/gigabyte.136
- Maas SA, Ellis BJ, Ateshian GA, Weiss JA. FEBio: finite elements for biomechanics. *J. Biomech. Eng.* 134,
  011005 (2012).
- Mahutga RR, Barocas VH, Alford PW. The non-affine fiber network solver: a multiscale fiber network material
  model for finite-element analysis. *J. Mech. Behav. Biomed. Mater.* 144, 105967 (2023).
  https://doi.org/10.1016/j.jmbbm.2023.105967
- MuMFiM: multiscale modeling of fibrous materials. arXiv:2306.09427.
- Cardona S, Peirlinck M, Fereidoonnezhad B. TopoGEN: topology-driven microstructure generation for in silico
  modeling of fiber network mechanics. *J. Mech. Phys. Solids* 205, 106257 (2025).
  https://doi.org/10.1016/j.jmps.2025.106257
- ToFiE: topology-aware fiber extraction. arXiv:2604.18230.
- Danilov A, et al. Methods of graph network reconstruction in personalized medicine. *Int. J. Numer. Meth.
  Biomed. Engng* (2015).
- Boman E, Dobrev V, Ibanez DA, Jansen KE, Kolev T, Merson J, Sahni O, Shephard MS, Smith CW, Stowell M.
  FASTMath unstructured mesh technologies. ATPESC (2025).
- Salloum M, Fabian N, Hensinger DM, Templeton JA. Compressed sensing and reconstruction of unstructured mesh
  datasets. arXiv:1508.06314 (2015).
- VTKHDF format specification. https://docs.vtk.org/en/latest/vtk_file_formats/vtkhdf_file_format/
