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

### A first case: the wall of an artery

Recorded on 27 December 2026. ATHEoRyOfeverything, a model of atherosclerosis meant to run on BioDynaMo, needs
blood flow and the mechanics of a wall that grows. Its requirements, with their reasons and sources, are in its
[`docs/heartbeat-and-growth.md`](https://github.com/markomanka/ATHEoRyOfeverything/blob/d93a691/docs/heartbeat-and-growth.md).
This is a plan: today its geometry is a volume of labelled voxels that does not grow, and no solver has been run.

**Decided there:**

- Flow and wall mechanics are solved outside the simulator, by a separate program, through files.
- The heartbeat reaches the cells as a summary of one beat for each place on the lumen, such as the mean shear.
- Growth **accumulates** while the wall stays still, and two rules decide what happens next. They were one rule until
  1 January 2027
  ([amendment](https://github.com/markomanka/ATHEoRyOfeverything/blob/96d6404/docs/heartbeat-and-growth.md#amendment-of-1-january-2027-growth-rate-r2-and-r3)):
  - **the wall takes a step** when any point of its surface has moved 5 µm, or when the lumen's area has changed by 3 %, whichever comes first;
  - **the solver runs again** when the lumen's area at any place differs by 3 % from that of the last solution, or after three days.

  Where a lesion covers only part of the circumference the wall can therefore move without a new solution: at 3 % of the lumen, one
  on a quarter of it has moved the surface there by 15 µm (computed by the model).

This note calls that a **solver exchange**. It is not abm-io's *exchange*, which moves agents between processes
and is the work of version 0.6.0.

```mermaid
flowchart TD
  A["Cells live and add tissue, hour by hour.<br/>The wall stays still; growth accumulates"] --> B{"Wall: 5 µm anywhere,<br/>or 3 % of the lumen?<br/>Flow: 3 days?"}
  B -- "none" --> A
  B -- "any" --> C["The accumulated growth moves the wall,<br/>and the cells with it"]
  C --> F{"Since the last solution:<br/>3 % of the lumen, or 3 days?"}
  F -- "no" --> A
  F -- "yes" --> D["The solver reads the new wall<br/>and computes one heartbeat"]
  D --> E["A summary comes back:<br/>shear, stress and stretch at each place"]
  E --> A
  A -. "a checkpoint may be taken here" .-> G[("Checkpoint")]
```

A checkpoint may fall between two solutions, so the shape of the wall is not enough to continue the same run:

| What a checkpoint must hold | Why | Can abm-io hold it? |
| --- | --- | --- |
| The wall as it is now | A run resumes on the same shape. The wall may move several times between two solutions, so it may not be the wall last solved on | As voxels, in a record, until `/environment` exists (below); as a mesh, no (M1) |
| Growth by place and kind of tissue: the total, and the part not yet applied | The part not applied decides when the wall moves next, and by how much | Yes, a table |
| A ledger for the whole vessel, one row per kind (cells by type, matrix, lipid, lipoproteins outside cells): what was added and removed since the start, and the sum of the absolute differences found at every move of the wall | Totals are checked against it at every solution; a restart must not reset either. Not by place, which would not balance without recording every movement between places | Yes, a table |
| The wall's mechanical state: its unloaded shape or prestress, and its stretch along the vessel | Without it wall and plaque get the wrong stretch | One value or more per place, a table; on a mesh, with M1 |
| The last summary of the heartbeat, for each place | Cells use it until the next solution | Yes, a table |
| The shear of the healthy vessel, at every place, solved with the same mesh and settings | Cells respond to shear relative to it | Yes, in the same table |
| When the last solution was made, the lumen's area at each place then, and the limits of the rule | Otherwise the solver is called at another moment, and the run is another | Yes, tables, with one row per limit so that another can be added |
| The solver and the mesh generator, their versions and settings; heart rate, pressure and flow at the inlet | Another version or setting may give another flow | Yes: `/components` for the programs, with a digest of the settings; a record for the numbers |
| Lipoproteins and other substances | They are fields | In a record, until `/environment` exists |
| Factors on the entry of each substance and on its diffusion, and a drift; neutral at first (1, 1 and 0) | The entry factor changes during the run, so its value now is part of the state | Yes, tables: one row per substance and place |

The rows marked *yes*, and a wall of voxels, are tried in toy form in `tests/checkpoint_solver_state_test.cc`: a run
stopped between two solutions calls the solver at the same hours as an uninterrupted one, and ends the same to the
bit. Without the growth not yet applied it ends differently, and nothing says so. The toy keeps the single rule of 27 December 2026, 3 % or
three days; the limit of 5 µm is one more row in its table of limits.

**Store what is always defined, and compute the rest.** The model needs the delay between shear and stretch, an
angle with no value where nothing stretches. What it stores instead is the first harmonic of each, two numbers that are
simply zero there; the delay is computed when needed. Where a stored value may still be undefined, a floating-point NaN comes
back as one: abm-io neither interprets nor refuses it. Integers have no such value and need a second field.

**A definition beside the unit.** Two numbers called a harmonic mean nothing without their formula, their time origin
and their sign, and the shear needs the direction that counts as positive. Each field, and each type, can carry such a
sentence into the file ([INTEGRATION.md](INTEGRATION.md), *Fields*). Words do not protect a resume: when a definition
changes, the type's version must be raised, and a resume from an older file is then refused.

**A record holding a whole grid** is a stopgap. Its values are a single row, so writing it needs a second copy of
the grid in memory, and nothing in the file says that they are a field with an origin and a spacing. It is enough for
a wall of voxels in a first port, not for large fields.

**Values added later stop older checkpoints.** A resume refuses a file whose fields differ from the model's, and
abm-io has no way yet to accept that. So a simulator that will need a value, even one that no rule uses at first,
stores it from the start. A **row** added later stops nothing. So what may one day differ from place to place is a table
with the place as a column, starting with one row for everywhere, and not a field per place.

The **fluid mesh** is made again from the wall, not stored. The run continues exactly only if the same wall always
gives the same mesh, and the solver does not start from its previous solution.

**Open, and not to be fixed in the format before the model's first flow experiment, which needs nothing from
abm-io:**

- Whether the wall is a mesh, or voxels from which a mesh is made for the solver. It decides whether M1 is needed.
- If a mesh, whether growth only moves its vertices, so that their connections are stored once, or it is meshed again.
- Whether a place on the lumen is a vertex, a face or a point of its own, and whether it keeps an identifier when
  the mesh is made again.
- Whether the summary of the heartbeat holds the right values, which the experiment tests.
- Whether the wall may wait for a solution, or has to move every day while only the flow waits. The model has set a test
  for it. In the second case little or no growth is left to apply, and the rest of the table stands.

### What continuum fields must leave room for

Recorded on 27 December 2026, before `/environment` is designed. The requirements are ATHEoRyOfeverything's (R9 to R15 in its
[`docs/pulsation-and-concentrations.md`](https://github.com/markomanka/ATHEoRyOfeverything/blob/4c11d8c/docs/pulsation-and-concentrations.md));
the proposals are abm-io's, and none is decided.

**The problem.** A wall that moves through a grid fixed in space leaves its substances behind, and that acts as a pump nobody
asked for. The BioDynaMo fork tried it on a simple slab moved back and forth: on a grid fixed in space no method kept
the profile, not even those that keep amounts exactly. So the model's substances live on a **grid attached to the tissue**. It is the wall at
its average pressure, as it was when the grid was last made; it moves with the tissue, and is made again when growth has
distorted it: eight times in a run, for growth spread evenly through the intima (computed; more below). `/environment` as specified, values with an origin, a spacing and a unit, would then
describe where the tissue was, not where it is.

**Proposed: a grid is described once, and each field names its grid.** Several substances share one grid, and all that is said of
it is true of all of them:

| Of a grid | Fixed in space | Attached to tissue |
| --- | --- | --- |
| Shape, origin, spacing | where the values are | where they were when the grid was made |
| Map: where each point of the grid is now | none | required |
| When it was made | none | optional, as information: no resume needs it |

The map is needed at every checkpoint, since most steps make no new grid. How much each voxel has stretched since the grid was
made follows from the map; the reverse does not hold, as a stretch does not say where the tissue is. A simulator that keeps the
stretch itself, step after step, rather than working it out from the map, has to save that too, or a resumed run may differ in the last
digits.

A checkpoint is written at the end of a step, whose order the model has fixed: cells read the concentrations and act; the wall moves,
the grid is made again if needed, and flow is solved again if due; the substances diffuse for the whole step. So cells always read
values that have diffused since the last grid, and nothing else has to be saved for them. That rests on a step of one
hour, against the ten minutes the substances need after a new grid; a step shorter than that would need another look.

`tests/checkpoint_tissue_grid_test.cc` tries this in toy form, in one dimension and with tables of its own: a run stopped right after a
new grid, or between two, equals one never stopped, to the bit. Without the map the resume goes ahead, and the run is another.

**A grid attached to tissue without its map is refused**, when it is written and when it is read: the model asked for this on 28 December
2026, after that result. Until `/environment` exists the check is the simulator's. A table that is missing is refused when it is asked for;
what nothing prevents is a simulator that does not ask, and takes the positions from the origin and the spacing.

**Nothing in abm-io depends on how many times the grid is made again.** The model makes a new grid when a voxel has doubled its volume, or
when one side is twice as stretched as another. From a healthy wall to the end of a run, when three quarters of the lumen are gone:

| Where the growth happens | New grids |
| --- | --- |
| Spread evenly through the intima | 8 |
| In a layer under the surface, 50 or 40 µm deep | 9 |
| 30 µm deep | 11 |
| 20 µm deep | 13 |
| 10 µm deep | 21 |

So "fewer than ten" needs a layer at least about 40 µm deep, and the model has not decided where its cells divide. A checkpoint holds the
present grid and its map, not the ones before, so the count changes neither its layout nor its size. *Corrected on 1 January 2027:* the
counts given here before, 7 or 8 and 9 to 17, left out the rule on stretch, as the fork found. The table is the
model's; a separate calculation on a ring, made for this note, gives the same numbers, and in it stretch is what calls for every new grid.

**Closed on 1 January 2027: the step near closure.** This note asked what happens when 3 % of the lumen is reached in less than the model's step of one
hour. Within a run that does not happen: the run ends when three quarters of the lumen are gone, after 46 solutions, the last ones 8.7 hours apart at the fastest
growth. The step of one hour stays, and so does its order, with one solution at most in a step. If the model ever followed a vessel further, the question
would return: to 98 % closed, a solution would be due every 40 minutes.

Regular grids come first, since the model needs no other. A new grid may have another shape; each checkpoint carries its own.

**Proposed: a field says what its numbers are, and abm-io checks that it does.** Words (`Doc`) are for people and are never
compared; these statements change the meaning of a number as a unit does, so they are treated as units are: stored
beside the values, and a resume with a different one is refused.

| Statement | Values | Whose |
| --- | --- | --- |
| Amount or concentration | an amount in each voxel; per volume of tissue; per volume of water; neither (a label, a temperature, a share) | abm-io's list |
| If per volume, which volume | as it is now; as it was when the grid was made | abm-io's list |
| Time | at a moment; averaged, and over what | abm-io's list |
| Attached to tissue or space | said by its grid | abm-io's list |
| Free or held | the model's own words, compared and not interpreted, as a component's `role` is | the simulator's |

A field that leaves one out is refused **when it is written**, so that no such file exists, and again when read.
"Neither" is an answer; silence is not. abm-io can check that a statement is there and is the model's, not that it is
true: a test such as swelling a closed box, where amounts stay and concentrations fall, is the simulator's.

*Which volume* matters on a grid attached to tissue. When tissue swells by 10 %, a concentration per volume as it is now falls
by 9.1 %, while the same content per volume as it was does not change at all. The model stores the concentration in the water of
the tissue as it is now, or the amount in each voxel. The two differ by the share of water, a field of its own, and by the change of
volume, which the map gives.

**Not on the grid: what is held.** Crystals, matrix and the lipoproteins retained on it are carried by cells, or by passive points that
move with the tissue, because making the grid again would blur them for good. Such points are a table of the simulator's own, not agents
(entry 16 of [RATIONALE.md](RATIONALE.md)), and can be stored today.

**Open:**

- Whether the map gives the corners of the voxels or their centres. Volumes need the corners.
- How such a field is shown. A mapped grid is not image data; as an unstructured grid it can be shown, in a larger file.

Until then, a simulator can keep these statements in a table of its own, one row per field, with an enumeration for each: a
missing column, or a value that is not an enumerator, is refused on reading. That the statements are the ones the
model expects is then the simulator's check.

## What this asks of visualization files

Nothing new in the format. VTKHDF, which abm-io plans to write for version 0.7.0, has types for polygonal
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
  at all or rebuilt from a shared file: decided with the exchange, in 0.6.0.
- Whether M1 is needed. Until 27 December 2026 no simulation that abm-io serves was known to change a mesh. The
  wall of an artery is a first case, in plan, if its simulator keeps it as a mesh (*A first case*, above).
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
