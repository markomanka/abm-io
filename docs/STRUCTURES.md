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

## The matrix is environment, not agents

Decided on 12 December 2026 (decision 16 of [RATIONALE.md](RATIONALE.md)); how it is represented was
decided on 13 December (decision 18): F, N3 or both, at the model's choice.

**Not agents.** A segment of matrix has no behaviour of its own: the matrix guides migration and
exploration, shapes diffusion and skews deposition by being boundary and context, not by acting. Making
each segment an agent would multiply the agents a simulator schedules, sorts and balances, for nothing
those agents would do.

**Passive, but not static.** Three properties keep it from being a lookup table, and each constrains the
design:

- **Cells rewrite it**: they degrade, deposit, cross-link and align it by traction. Its state must be
  changeable locally, and what changes must keep an identity across a resume.
- **It holds signals**: growth factors bound to the matrix are released when it is degraded, so it
  carries state beyond its geometry.
- **It deforms and transmits force**: fibrous matrix carries a cell's traction far beyond the cell, one way
  cells sense each other at a distance. That needs a mechanical update, which is an operation of the
  simulator, not a behaviour, and not something abm-io computes.

The matrix therefore sits where a simulator keeps its diffusion grids: an environment that agents read
and write, with operations of its own.

**The representation in memory and the layout in a file are separate choices.** The first belongs to the
simulator; abm-io needs only that identities survive the round trip, so that a file can be laid out by
what measures best.

## Hypotheses for representing the matrix

**F. Fields on a grid.** Density, orientation and anisotropy per voxel, as in the matrix model of Metzcar
et al. (bioRxiv 2022.11.21.514608) for PhysiCell. The cheapest, already covered by abm-io's continuum
fields, and enough where the matrix is context. It loses fibre-level topology: which fibres touch, guidance
along a single fibre, the percolation of stiffness.

**N3. A discrete network that is not agents.** A structure kind in the schema, beside agent types, with
stable identifiers, a spatial index of its own, and attributes that cell behaviours query and modify.
Needed where topology matters: engineered scaffolds, and possibly vessels as centrelines. Adds a kind that
every reader must know.

**F and N3 may coexist** in one simulation, for instance a field for bulk matrix and a network for a
scaffold within it, and abm-io is to accept both. Which a model uses is a modelling choice, not abm-io's.

**N1, kept as a baseline only.** Nodes as an agent type and segments as a relation, which `INTEGRATION.md`
already allows. Measured beside F and N3 so that the cost of the new kind is known, not assumed.

**N2, dropped.** Segments as agents with their end nodes, the choice PhysiMeSS made for fibres. Dropped
for the reason above. **What would bring it back:** a model in which segments behave by themselves, for
instance a matrix component that self-assembles by rules of its own.

What is to be measured rather than assumed, by a mock run without a simulator (run on 13 December 2026;
the results are in [FINDINGS.md](FINDINGS.md), *The matrix as fields, as a network, or as agents*):

- bytes per layout, and how they grow as remodelling accumulates;
- whether identities stay stable through cuts, deposits and cross-links, and whether a restore is exact;
- the fraction of segments cut by partitions of 2 to 64 subdomains, which is what an exchange would cost;
- for N3, how many segments a cell's local query examines, counted rather than timed;
- for F, what the field loses of the network it was derived from, in alignment and connectivity.

Two things the mock cannot decide: whether cells remodel the matrix in a given model, which is a
modelling question, and the cost of neighbour search inside a simulator, which is measured there.

## The layout of a network, decided

Proposed on 13 December 2026 from the mock run, and decided the same day (entry 18 of
[RATIONALE.md](RATIONALE.md)); specified in `INTEGRATION.md`, *Structures*, and implemented by
`CheckpointWriter::WriteNetwork` and `CheckpointReader::ReadNetwork`. N3 needed a place, a kind and
checks, not a new container: the mock wrote it with the existing table writer.

```
/structures/<name>               attribute abmio_structure = network
/structures/<name>/nodes/uid, /<field>                 one row per node
/structures/<name>/segments/uid, /nodes, /<field>      one row per segment; nodes is n × 2 node identifiers
/identifiers                     space, next: a row per space, two of them each network's
/environment/<name>              F, as a continuum field (density, orientation tensor)
```

- **N3 for a network, F for a field, both allowed in one file.** F kept bulk alignment exactly and lost the
  single fibre, the components and the percolation: a fibre network stopped spanning with 35–40 % of its
  segments cut while F still spanned at 95 %. Which a model needs is its own choice; the file holds either.
- **Each segment keeps an identifier.** Under LZ4 alone it cost 3 to 4.6 bytes compressed, 10–48 % of a
  segment's row; with identifier columns shuffled before LZ4 (entry 17), a byte or less, and N3 costs
  0–3 % more than N1 a segment. Without it, N1's edge table could not tell about a thousand re-joined pairs
  in a run of 10⁶ segments from the segments cut before them, and a simulator with segment identifiers in
  memory would reissue all of them on every restore. N1 stays what `INTEGRATION.md` already allows, not the
  layout for networks.
- **Endpoints as node identifiers**, as references are everywhere else in the format, so that a row means
  the same after any cut.
- **The next identifiers in one table, `/identifiers`, not in a record per network.** Proposed as a record
  under `/records/<name>`; changed when deciding, because records are named by type and a network by the
  model, and because agents needed the same row: the rule of one past the largest identifier would reissue
  the identifier of whatever was newest and removed before the checkpoint, for agents as for segments. One
  table with a row per space covers agents and any number of networks.
- **Rows in identifier order** where the simulator can give it. Spatial order cost 1–9 % more bytes under
  LZ4 alone and 40–99 % with identifier columns shuffled, and cut the chunks one subdomain of 64 reads from
  99 % to 16–27 % of a fibre network's segment table. That matters only if each process rebuilds N3 from a
  shared file, which is still open below. The format does not impose an order.
- **Malformed is refused**, on writing and on reading, with the row named: an identifier 0 or repeated, an
  end that names no node or both ends at one node, a next identifier missing or not beyond every
  identifier of its kind. Checking cost about 0.15 µs a row in the sandbox, about 55 ms each way for a
  network of 3 × 10⁵ segments.
- **Not in the file:** the spatial index. N3 needed one over segments (it tested five times fewer segments
  than N1's search through nodes on fibre networks), but it is the simulator's, built on restore.

## Hypotheses for storing a mesh

**M1. In the checkpoint, as tables.** Vertices, cells with their types, offsets and connectivity, fields
on vertices or cells; the same layout as above. Needed when the simulation changes the mesh (adaptation,
growth).

**M2. Outside the checkpoint, by reference.** A mesh the simulation does not change is recorded among the
run's dependencies by its content hash, as decision 11 of [RATIONALE.md](RATIONALE.md) records other
inputs, and stays in whatever format produced it. A resume with a different mesh stops, naming it.

Both may be needed: M2 for a fixed domain, M1 for a structure that grows.

## What this asks of visualization files

Nothing new in the format. VTKHDF, which abm-io plans to write for version 0.6.0, has types for polygonal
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

- How a segment of N3 across a process boundary is owned, and whether N3 is exchanged between processes
  at all or rebuilt from a shared file: decided with the exchange, in 0.5.0.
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
- Metzcar J, Duggan BS, Fischer B, et al. A model of multicellular communication mediated through
  extracellular matrix microstructure. bioRxiv (2022). https://doi.org/10.1101/2022.11.21.514608
- Danilov A, et al. Methods of graph network reconstruction in personalized medicine. *Int. J. Numer. Meth.
  Biomed. Engng* (2015).
- Boman E, Dobrev V, Ibanez DA, Jansen KE, Kolev T, Merson J, Sahni O, Shephard MS, Smith CW, Stowell M.
  FASTMath unstructured mesh technologies. ATPESC (2025).
- Salloum M, Fabian N, Hensinger DM, Templeton JA. Compressed sensing and reconstruction of unstructured mesh
  datasets. arXiv:1508.06314 (2015).
- VTKHDF format specification. https://docs.vtk.org/en/latest/vtk_file_formats/vtkhdf_file_format/
