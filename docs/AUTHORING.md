# Models as code: authoring, analysis and tracing

A design note, not a plan. Nothing here is scheduled. It records, while the decisions are still cheap, what
the descriptions of [INTEGRATION.md](INTEGRATION.md) would need so that tools above abm-io (an interface for
writing a model, typed analysis in Python, a viewer of what ran) can be generated from them rather than
written by hand. Writing models is the simulator's business, not abm-io's; abm-io's part is the description.

## Where the idea came from

On 14 December 2026 we looked at NOOA (NVIDIA Object Oriented Agents, `NVIDIA-NeMo/labs-OO-Agents`,
Apache 2.0, described by its authors as research software). Its agents are LLM-driven, not simulated, but
its design makes one point that transfers: **one declaration does every job**. An agent is a Python class:
typed fields are its state, methods its capabilities, docstrings its documentation, type annotations its
contracts; it is tested with pytest and versioned with the rest of the code, and every call is traced by
default. Nothing is declared twice, so nothing drifts.

A second example, read on 16 December 2026: Ruscone, Vazquez and Valencia [bioRxiv
10.1101/2025.09.10.675105, 2025] connect a language model to NeKo, MaBoSS and PhysiCell through Model Context
Protocol servers, some 60 tools, and build a multiscale model from one prompt. Three of their design points
have counterparts here: a session manager whose history lets a long workflow resume (abm-io's checkpoints);
errors that tell the model what to do next (abm-io's decoders, which name the row they refuse); and, because
different models and prompts gave different networks from the same request, their call to log tool calls and
record decision paths for reproducibility (item 5 below). Their servers sit above the simulator, as any such
interface would sit above abm-io.

## What abm-io already has

The same principle, for C++: `abm-gen` derives a type's description from the simulator's own headers
([GENERATOR.md](GENERATOR.md)), and a side file adds only what a header cannot say. A field's description
carries its name, kind, element type, enumerators, roles, an optional **unit** and an optional **ontology
term**; types and relations carry a term too. A file therefore already says what each column is and in
which unit, without the simulator's source.

## What is missing

1. **Documentation text.** *In the library since 27 December 2026* (`Field::Doc`, `kDoc`, and `doc` in a side file;
   [INTEGRATION.md](INTEGRATION.md), *Fields*). Optional, carried into files unchanged, never used to decide
   anything. The first need was the harmonics of shear and stretch in a growing vessel
   ([STRUCTURES.md](STRUCTURES.md)), useless without their formula, time origin and sign. Taking the text from
   comments in the headers was left out: they are written for programmers. It can be added, on request, if side
   files prove too much work.
2. **Typed classes in Python, from a file.** A reader that turns a checkpoint's descriptions into Python
   classes (typed fields, units and ontology terms as metadata, the documentation text as docstrings) and
   its tables into instances or arrays of them. Analysis would then name fields as the model does, and a
   changed model would show as a changed class, not as a missing column. With item 1, this needs nothing
   from the simulator beyond what it already writes.
3. **Behaviours by name** (#87). A model that is "a class with methods" needs its behaviours identifiable by
   name in the file; that is the precondition for any interface, test or trace that refers to them.
4. **A trace of what ran.** Which behaviour ran on which agent at which step, nested as calls are, for a
   viewer to drill into. It is a different stream from checkpoints, far larger, and needs selection or
   sampling to be affordable; it belongs with visualization (0.7.0), and its cost is a question for
   [LATENCY.md](LATENCY.md) first.
5. **Recorded external decisions.** A behaviour may call something whose answer cannot be recomputed from
   the checkpoint: a language model, a remote service, a person. This is plausible for small models of
   people and organisations, with a few such decisions per step, and implausible for multicellular models
   of millions of agents. The restart guarantee then holds only if the answers are **recorded** and
   **replayed** on resume, as the state of random number generators is: an append-only stream of
   (step, agent, behaviour, request digest, answer) beside the checkpoint. It extends item 5 of
   [LEARNED-OPERATIONS.md](LEARNED-OPERATIONS.md), *What would have to be added*: weights recorded by
   content make a learned operation reproducible; an oracle without weights can only be replayed. We know
   of no agent-based format that records this; that is a hypothesis to check before designing it.

## Hypotheses, and what would decide

- Items 1 and 2 are small and self-contained: issue #127.
- Item 4 waits for the visualization files; the decision is whether a trace is a table in the same file, a
  separate file, or an existing tracing format that a viewer already reads.
- Item 5 is an open decision (#128). It matters only once a model that abm-io serves calls an oracle; until then,
  the note keeps the format from closing the door (an append-only stream keyed by step fits the layout of
  [INTEGRATION.md](INTEGRATION.md) without changing it).

## What this note deliberately does not propose

No language-model runtime in abm-io, and no interface for writing models. Code generated by a model at run
time is untrusted, as the input of abm-io's decoders is; NOOA's own documentation
calls its checks on generated code defence in depth rather than containment, and recommends isolating the
operating system. A simulator that adopts such behaviours inherits that obligation; abm-io records what they
decided.
