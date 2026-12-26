# When a checkpoint cannot be saved

A proposal for 0.6.0, of 26 December 2026. **Nothing here is built, and nothing is decided**: the questions
at the end are for the owner. It starts from one of his: when the disk is full, is the user told and offered
another place, or is everything lost?

Related: [INTEGRATION.md](INTEGRATION.md), *Checkpoint files*, is the contract; [RATIONALE.md](RATIONALE.md)
entry 10 is the rule that a checkpoint is visible only when complete; [FINDINGS.md](FINDINGS.md), *A disk
that fills up*, has the measurements; [STORAGE-BACKENDS.md](STORAGE-BACKENDS.md) is about other kinds of
storage, this note about another folder.

## What happens today

- The call that failed returns `kIo` and a sentence saying what could not be written. abm-io prints nothing.
- The previous checkpoint stays in force and whole.
- The simulation's state is untouched, since writing only reads it. The simulator may save again at once.
  Tried on 26 December 2026 on a disk that was full: saving in another folder worked, and so did saving in
  the first one once room was made, both in the same process, both read back exactly.

So nothing is lost when a save fails, provided that the simulator looks at the answer and acts on it. Every
simulator would have to write that part itself, and it is easy to get wrong in the ways below.

## Who decides what

**abm-io does not ask the user.** Most long runs are on clusters, with nobody watching, and a library that
stops to ask would hold an allocation until it expires. Asking is for the simulator, which knows whether
anyone is there. abm-io's part is to make the answers easy to carry out.

## The proposal

**1. A list of folders, tried in order.** Given before the run. A save that fails with `kIo` in the first is
made again, whole, in the next. A refusal for any other reason, such as a description that does not
validate, is returned at once: it would fail everywhere.

**2. A hook, called when a save has failed in every folder.** It receives what failed, where and why, and
answers one of three things: *try again*, *use this folder*, *give up*. An interactive program can show a
dialogue and wait for a disk to be plugged in; a batch script can send a message and give up. Without a
hook, the save gives up and returns every folder's reason. The simulator then decides whether to stop or to
go on without that checkpoint, as today.

As a sketch, whose names are open:

```cpp
struct SaveFailure {
  std::string checkpoint;
  std::vector<std::pair<std::string, std::string>> tried;  // folder, reason
};
struct SaveAnswer {
  enum { kTryAgain, kUseFolder, kGiveUp } what = kGiveUp;
  std::string folder;  // for kUseFolder; tried first from then on
};
struct SavePolicy {
  std::vector<std::string> folders;
  std::function<SaveAnswer(const SaveFailure&)> on_failure;  // may be empty
};

// `write` writes this process's part into the directory it is given, and may
// be called more than once.
Status SaveCheckpoint(const std::string& checkpoint, SavePolicy* policy,
                      const std::function<Status(const std::string& directory,
                                                 std::string* why)>& write,
                      std::string* saved_in, std::string* why);

// The newest checkpoint of all the folders.
Status FindNewest(const std::vector<std::string>& folders, FoundCheckpoint* out,
                  std::vector<std::string>* unreachable, std::string* why);
```

`PrepareCheckpoint`, `CommitCheckpoint` and `FindLatest` stay as they are, for simulators that prefer to do
this themselves.

## What makes it harder than a loop

**Which checkpoint is the newest.** Each folder has its own `latest`, and nothing in them says which is
newer: names are free text, clocks differ between machines, and the step goes back when a run is resumed
from an older checkpoint. *Proposed:* the manifest carries a sequence number, one more than the highest this
run has seen in any folder. That raises the manifest's format to 2, which older readers refuse by name, as
they already do.

**A folder that is not there at restart.** If the newest checkpoint is on a disk that is no longer plugged
in, the restart would quietly continue from an older one. *Proposed:* `FindNewest` lists the folders it
could not read and refuses to choose unless told to go on without them, in the spirit of the strict resume
(entry 11). A folder that was never used is not an error if it can be reached and is empty.

**Room taken by the attempt that failed.** Its `.tmp` file stays, on a disk that has none to spare.
*Proposed:* the writer deletes the `.tmp` file it was writing itself, and nothing else. A complete
checkpoint is never deleted to make room: which ones to keep remains the caller's choice.

**Runs of many processes.** One process may fail while the others succeed, and the parts of a checkpoint
must be together. So all of them must learn of the failure, and all must write again in the same folder. The
hook is called in one process and its answer sent to the rest. abm-io's library does not depend on MPI; the
transport interface of 0.6.0 (#84) is where the two messages needed, "did anyone fail" and "the answer is",
belong. A fallback folder must also be one that every process, and whoever restarts, can reach: a node's own
disk is not.

**Checkpoints written behind the simulation**, if experiment 3 of [LATENCY.md](LATENCY.md) leads there. The
failure arrives when the simulation has moved on, so the copy must be kept until a save succeeds or is given
up, and the hook runs on the writing thread. A later checkpoint waits meanwhile.

## What it cannot do

- Save a run whose process is killed, or whose simulator ignores the answer.
- Know in advance that a save will fit. Asking the file system for its free space is cheap and could warn
  early, but quotas and other programs make the answer unreliable: it can add a warning, never replace the
  check after writing.
- Prevent HDF5 1.10.10 from crashing when the process ends after a file it could not close. The checkpoints
  saved after the failure are whole.

## How it would be tested

With the failures `tests/disk_failure_test.cc` already produces: a part cut at any size, each write and each
flush failing in turn. For each, with two folders: the checkpoint is in the second, restores exactly, and
`FindNewest` returns it. Then: the hook makes room and *try again* succeeds; the hook names a third folder;
no hook and no room return every reason, with the previous checkpoint in force; a folder missing at restart
is reported; with two processes and one failing, both parts end in the same folder.

## Questions for the owner

1. **Both parts, or the list alone first?** Recommended: both. The list serves clusters, the hook serves
   someone at a desk, and they share all the difficult parts above.
2. **A sequence number in the manifest?** Recommended: yes. The alternative, reading the step from each
   checkpoint, changes no format but picks wrongly after a resume from an older one.
3. **May abm-io delete its own failed `.tmp`?** Recommended: yes, that file only.
4. **Refuse a restart when a folder cannot be read?** Recommended: yes, with a way to go on.
5. **Is 0.6.0 the place?** Recommended: yes. It adds to the interface and changes the manifest, so it needs
   a minor version, and it needs the transport interface that 0.6.0 brings. The part for a single process
   could come first.
