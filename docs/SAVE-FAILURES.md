# When a checkpoint cannot be saved

A design for 0.6.0. Proposed on 26 December 2026, **decided on 28 December 2026** (*Decided*, at the end), and built
for a single process (*What is built*, next). It starts from a question of the owner's: when the disk is full, is the user told and offered another place, or
is everything lost?

Related: [INTEGRATION.md](INTEGRATION.md), *Checkpoint files*, is the contract; [RATIONALE.md](RATIONALE.md)
entry 10 is the rule that a checkpoint is visible only when complete; [FINDINGS.md](FINDINGS.md), *A disk
that fills up*, has the measurements; [STORAGE-BACKENDS.md](STORAGE-BACKENDS.md) is about other kinds of
storage, this note about another folder.

## What is built

As of 2 January 2027, on `main`, for a single process:

| Part | State |
| --- | --- |
| The channel for messages, `Notice` and `Notify` (`include/abmio/notice.h`), set in `CheckpointOptions` | built |
| The writer deletes its own unfinished `.tmp`, and says so | built |
| The save policy: folders in order, the hook, `CheckpointSaver` (`include/abmio/save.h`) | built |
| The sequence number, the step and the time in the manifest (`include/abmio/manifest.h`) | built |
| The file `newest`, which tells every folder which checkpoint is the newest | built |
| `FindNewest`, with the wait for a missing folder | built |
| Writing over a checkpoint left just before it became visible | built |

All of it is for 0.6.0. Not built: the part for runs of many processes, which needs the transport interface (#84), and checkpoints written behind the
simulation.

## What happens today

- The call that failed returns `kIo` and a sentence saying what could not be written.
- The unfinished file is deleted, and a message says so if the simulator has connected one.
- The previous checkpoint stays in force and whole.
- The simulation's state is untouched, since writing only reads it. The simulator may save again at once.
  Tried on 26 December 2026 on a disk that was full: saving in another folder worked, and so did saving in
  the first one once room was made, both in the same process, both read back exactly.

So nothing is lost when a save fails, provided that the simulator looks at the answer and acts on it. `CheckpointSaver` does that
part; a simulator that writes it itself can easily get it wrong, in the ways below.

## Who decides what

**abm-io does not ask the user.** Most long runs are on clusters, with nobody watching, and a library that
stops to ask would hold an allocation until it expires. Asking is for the simulator, which knows whether
anyone is there. abm-io's part is to make the answers easy to carry out.

## The design

**1. A list of folders, tried in order.** Given before the run. A save that fails with `kIo` in the first is
made again, whole, in the next. A refusal for any other reason, such as a description that does not
validate, is returned at once: it would fail everywhere. What is wrong with the folder and not with the checkpoint, such as a damaged
`latest`, counts as a failure of the folder.

**2. A hook, called when a save has failed in every folder.** It receives what failed, where and why, and
answers one of three things: *try again*, *use this folder*, *give up*. An interactive program can show a
dialogue and wait for a disk to be plugged in; a batch script can send a message and give up. Without a
hook, the save gives up and returns every folder's reason. The simulator then decides whether to stop or to
go on without that checkpoint, as today.

As built, in `include/abmio/save.h`:

```cpp
struct SavePolicy {
  std::vector<std::string> folders;
  std::function<SaveAnswer(const SaveFailure&)> on_failure;  // may be empty
  Notify notify;  // where messages go; see "How the user is told"
};

class CheckpointSaver {  // one for each simulation
 public:
  explicit CheckpointSaver(SavePolicy policy);
  Status Start(std::string* why);  // before the simulation starts
  // `write` writes this process's parts into the directory it is given, and may
  // be called more than once.
  Status Save(const std::string& checkpoint, uint32_t parts, const SimulationRecord& at,
              const WriteParts& write, std::string* saved_in, std::string* why);
};
```

And for a restart, in the same header:

```cpp
// SavePolicy also has:
//   std::chrono::seconds wait_for_folders{600};         // 0: do not wait
//   std::string wait_option_name = "wait_for_folders";  // as the simulator's users know it
//   std::function<MissingAnswer(const MissingFolders&)> on_missing;  // may be empty

// The newest checkpoint of all the policy's folders. It may have to warn, wait and ask.
Status FindNewest(const SavePolicy& policy, FoundCheckpoint* out,
                  std::vector<std::string>* unreachable, std::string* why);
```

A simulator that restarts calls `FindNewest` first, and then makes a `CheckpointSaver` to go on saving: `Start` creates folders, and
`FindNewest` has to see them as they were.

`PrepareCheckpoint`, `CommitCheckpoint` and `FindLatest` stay, for simulators that prefer to do
this themselves.

**What the saver does, beyond trying the folders in order** (built on 1 January 2027, decisions 8 to 10 below):

- **`Start` checks every folder and creates those that do not exist.** It refuses a folder that cannot be used, one named twice, and one
  whose `latest` is damaged or has no number: at the start little is lost, and the numbers could not be trusted later.
- **Later, such a folder is passed over with a warning**, since the saver knows the highest number already. So is a folder that has
  disappeared, or has lost its `latest`, or has one older than before: it may be a disk that was unplugged, whose empty folder is on another
  disk. No folder is created during a run, except one the hook names. A folder emptied on purpose is accepted at the next `Start`.
- **Before leaving a folder whose parts are whole, it commits once more there.** Only the manifest and `latest` are written again.
- **A copy in another folder has a number of its own**, so no two share one, and numbers may have gaps.
- **Small `.tmp` files of the manifest and of `latest` are deleted** after a commit that failed, with a message. Finished parts are not: a
  warning names them and their size. If only the last flush failed, the checkpoint is whole there too, and the warning says so.
- **Every save begins again with the first folder.** On a disk that stays full this costs, each time, the writing up to the point where it fills.

- **It tells every folder which checkpoint is the newest**, in the file `newest` (below), at the start and after each save. A folder it
  cannot tell gives one warning, until it can be told again: so the loss of a second folder is known before it is needed.

## How the user is told

Until this note nothing was designed for this: abm-io returned an answer and a sentence, printed nothing, and had no way to say
something while it worked. Trying another folder, deleting a file and waiting are things a user must hear about, so abm-io gets
**one channel for messages**, which the simulator connects to its own log:

```cpp
struct Notice {
  enum Level { kInfo, kWarning, kError } level = kInfo;
  std::string text;  // a whole sentence, with the folder or file it is about
};
using Notify = std::function<void(const Notice&)>;
```

**It is set for each object, never for the whole process**: in the options a writer or a reader is opened with
(`CheckpointOptions`), and in the save policy. One process may hold several simulations, and each must be
able to send its messages to its own log. BioDynaMo can hold several, with one active at a time, as its fork reports. So abm-io
has no function that sets a channel for everyone, and an object that was given none uses the standard error stream, whatever
the others were given.

| What happened | Level |
| --- | --- |
| An unfinished file was deleted: its path and size | information |
| An unfinished file could not be deleted: why, and that it may be deleted by hand | warning |
| A folder failed and the next one is tried; the checkpoint is not where it was expected | warning |
| A folder is missing at restart, and abm-io is waiting for it: how long at most, and which option changes that | warning, repeated |
| The wait ended: the folder is back; or the hook answered to go on without it | information; warning |
| The restart stopped | error, besides the answer returned |
| A folder could not be told which checkpoint is the newest | warning, once until it can |
| A checkpoint that a killed run left is written again | information |
| The save failed in every folder | error, besides the answer returned |

- **Messages inform, the hook asks.** A message expects no answer, so a simulator may connect the messages and leave the hook empty.
- **Without a connection, warnings and errors go to the standard error stream**, so that none is lost in silence.
  Information is dropped.
- **A function that throws does not stop the run**: the exception is dropped, and a warning or an error goes to the standard error stream.
- With many processes, one of them speaks. With checkpoints written behind the simulation, a message may come from the writing
  thread, and the simulator's function must allow it. So must a function shared by simulations that save from different threads.
- The log cannot be a file of abm-io's: the disk it would be written to may be the one that is full.
- **The save policy also carries the limit for waiting and the name of the simulator's own option** (`wait_for_folders` and
  `wait_option_name`), so that a warning names something the user can change.

BioDynaMo has a log with the same three levels (`Log::Info`, `Log::Warning`, `Log::Error`), so the fork's part is a function of a
few lines. How its users are asked, and whether they are, is the fork's to design.

## What makes it harder than a loop

**Which checkpoint is the newest, and how far behind the others are.** Each folder has its own `latest`, and nothing in them
says which is newer: names are free text, clocks differ between machines, and the step goes back when a run is resumed
from an older checkpoint. So the manifest carries a **sequence number**, one more than the highest this run has seen in any folder.
That raises the manifest's format to 2, which older readers refuse by name, as they already do.

As built, for one folder: the number is one more than that of the checkpoint `latest` names, and is written in `latest` as well as in
the manifest, because a simulator may delete the checkpoint before to make room for the next. With several folders the saver
takes the highest of them, and remembers it when a folder is gone.

**Checkpoints without a number are refused** (decided on 30 December 2026). They are those of 0.3 to 0.5.2, and no simulator had used
them: abm-io's connection to BioDynaMo has not been tried yet. The BioDynaMo fork confirmed on 2 January 2027 that it keeps none. A folder that holds one is refused by name, when a checkpoint is
looked for and before a new one is written there. The alternative, to count them as older than any numbered one, would have kept a
rule for files nobody has. A run that began from a save made by other means, such as BioDynaMo's current backup, is another matter: it is
accepted and labelled ([INTEGRATION.md](INTEGRATION.md), *Provenance*, `LegacyOrigin`).

The number orders checkpoints; it does not say what is lost by using an older one. So the manifest also carries the **step and
the simulated time**, and after each save every folder that can be reached is told, in a small file, which checkpoint is
now the newest, where it is, and those three values. As built, `<folder>/newest`, replaced by rename as `latest` is:

```json
{"abmio_newest": 1, "sequence": 41, "checkpoint": "s41", "step": 4100, "time": 68.5, "time_unit": "min", "folder": "/media/usb/run7", "folders": [
  "/home/me/run7",
  "/media/usb/run7"
]}
```

- It is there from `Start` on, with `sequence` 0 and no checkpoint at first. So **an empty folder is known to be wrong**: when a disk is unmounted,
  an empty folder of the same name may stay. A folder that is in `folders` and has neither `latest` nor `newest` counts as missing, at a restart
  and during a run.
- It is written if possible. Where it could not be, it is older than the truth, and abm-io cannot know it: so it only ever
  adds a reason to wait, and never takes one away. The one use of `folders` that does is this: if every folder the run has used has been
  read, a folder that is missing and not among them is new, and is not waited for.
- It decides nothing about a single folder: `latest` does, as before. `FindLatest` does not read it.
- **abm-io never opens a path read from it.** It is shown to the user. A file may be damaged, or come from another machine, and names read from
  files have never been allowed to lead elsewhere.

**A folder that is not there at restart.** If the newest checkpoint is on a disk that is no longer plugged in, the
restart would quietly continue from an older one. So abm-io **warns and waits, up to a time limit**, since waiting has a cost: on a
cluster it uses up the allocation. It looks again every second. The first warning says everything needed to act, and later ones
repeat it with the time left, every minute or every tenth of the limit, whichever is longer:

> The folder /media/usb/run7 cannot be read: it is missing. The newest checkpoint is number 41, at step 4100 and time 68.5 min, in
> /media/usb/run7. The newest that can be read is number 38, at step 3800 and time 63.5 min, in /home/me/run7. Waiting for 10 minutes at
> most, until 07:36; then the restart stops, and nothing is lost. To wait longer, or not at all, change `wait_for_folders` (now 10 minutes).

- **The wait ends** when the folder is back; when the simulator answers through the hook `on_missing`: go on without it, look in another folder
  too, or stop; or at the limit. The hook is called once before waiting, and at the limit, where it may also answer to wait as long once more.
- At the limit the restart **stops** with an error that names the option again, and says what can be done. It never goes on from the older
  checkpoint by itself. Without a hook, whoever wants the older one takes the folder out of the list, and deletes the file `newest` that the
  message names.
- **A missing folder is waited for even if the newest checkpoint known can be read.** What the other folders were told may be old.
- **It does not wait when that cannot help**: when every folder can be read, but one was told of a newer checkpoint than any of them has.
  That is the case of a folder the hook named during the run, if the policy of the restart does not have it. The hook is asked, or the restart
  stops at once and names the folder to add.
- **Damage is refused at once**: a `latest` or a `newest` that cannot be understood, or a newest checkpoint that is not whole. Waiting does
  not mend it, and the one before is not taken in its place.
- **The limit is 10 minutes unless the simulator sets another**: enough to plug in a disk, little on an allocation. Zero means
  not to wait. The value is a guess, to be looked at again with use.
- The warning names abm-io's option. A simulator that gives its users another name for it passes that name on, so that the message
  tells them something they can change. BioDynaMo will set its own limit and pass its own option's name (agreed on 28 December 2026).
- A folder that was never used is not an error if it can be reached and is empty.
- **`FindNewest` is for a restart, not for asking whether there is anything to restart from.** Before the first run no folder exists, which looks the
  same as all the disks being away, so it would wait. The message says so.

**A checkpoint left just before it became visible** (found on 1 January 2027, decision 11). A save ends with two small files: the manifest, and
then `latest`, which makes the checkpoint visible. A run killed between the two leaves a whole checkpoint that nobody can see. Started again from the
one before, the run reaches the same step, and until 0.6.0 its save was refused as "already complete", every time, until someone deleted the folder by hand.

Now such a checkpoint is **written over**. It is recognised by its number: numbers only go up, so if `latest` has not reached the manifest's number,
it never named that checkpoint. In detail, for a checkpoint that has a manifest:

| `latest` in that folder | The checkpoint |
| --- | --- |
| names it | is the newest: refused |
| names another, with a higher number | has been visible: refused |
| names another, with the same number or a lower one | was never visible: written over |
| is missing, and `newest` has a lower number | was never visible, as when the first save of a folder is cut short: written over |
| is missing, and so is `newest`, or it has the same number or a higher one | may have been visible: refused |

- A manifest that cannot be read, or that names another checkpoint, is refused too: nothing is known about it.
- It holds for `PrepareCheckpoint` as for the saver. The saver gives a message.
- While it is being written again it is no more visible than before, so a second interruption does no harm.
- **Whoever turns `latest` back by hand** to an older checkpoint also lets the later ones be written over, as the run reaches their names again.
- Tested by ending the process at each of the ten flushes of a save, for a first and for a second checkpoint, and starting it again
  (`tests/disk_failure_test.cc`).

**Room taken by the attempt that failed.** Its `.tmp` file would stay, on a disk that has none to spare. The writer deletes the
`.tmp` file it was writing itself, and nothing else, and says so in a message with the file's path and size. It does so when `Close`
fails, when the writer is opened again, and at the latest when it is destroyed: after a call that failed, but also when the
simulator gave up for a reason of its own, since a file that was never closed cannot be read. It does nothing for a process that is
killed. The manifest and the pointer have small `.tmp` files too, which `CommitCheckpoint` leaves when it fails: it has no channel to
say that it deleted them. The saver has one, and deletes them. A complete checkpoint is never
deleted to make room: which ones to keep remains the caller's choice.

**Runs of many processes.** One process may fail while the others succeed, and the parts of a checkpoint
must be together. So all of them must learn of the failure, and all must write again in the same folder. The
hook is called in one process and its answer sent to the rest. abm-io's library does not depend on MPI; the
transport interface of 0.6.0 (#84) is where the two messages needed, "did anyone fail" and "the answer is",
belong. A fallback folder must also be one that every process, and whoever restarts, can reach: a node's own
disk is not.

**Checkpoints written behind the simulation**, if experiment 3 of [LATENCY.md](LATENCY.md) leads there. The
failure arrives when the simulation has moved on, so the copy must be kept until a save succeeds or is given
up, and the hook runs on the writing thread. A later checkpoint waits meanwhile.

**Two threads saving at once need a thread-safe HDF5.** That is a build with one lock around the whole library: the saves are then
safe, and take turns inside HDF5. With any other build, two threads must not be in HDF5 at the same time, whichever
simulations or files they work on. BioDynaMo has one active simulation at a time, so it will not save two at once (its fork, 28 December 2026).
Builds looked at on 28 December 2026. Thread-safe: conda-forge's 2.2.0 and 2.3.0 without MPI, on Linux and on macOS, both
Intel and Apple silicon; conda-forge's 2.3.1 with MPI (MPICH on Linux and Apple silicon, Open MPI on Intel macOS); Ubuntu
24.04's 1.10.10 without MPI. **Not thread-safe: Ubuntu 24.04's 1.10.10 with Open MPI.** Not looked at: Ubuntu 26.04's, Ubuntu's with
MPICH, and Homebrew's.

*Deferred, 28 December 2026:* whether abm-io refuses a second save while one is going on, if HDF5 is not thread-safe, is decided
together with checkpoints written behind the simulation ([FINDINGS.md](FINDINGS.md), *Checkpoints written behind the
simulation*), which raise the same question. abm-io could ask HDF5 while running (`H5is_library_threadsafe`); it would need a count
shared by the whole process, and would not see the simulator's own calls to HDF5. Until then keeping the saves apart is the simulator's part.

## What it cannot do

- Put two branches of a run back together. If a restart goes on without a missing folder, as the hook may ask, and other folders were not told
  what it holds, the same numbers may be given twice. When the folder comes back, its checkpoints and the new ones cannot be told apart by number.
- Tell a folder unmounted during a run from the folder it was, if `newest` could not be written there and it held no checkpoint.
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
is waited for, with a warning that names the distance, the limit and the option that changes it, and the wait ends in each of its ways, at the limit included; every deletion
and every change of folder gives its message, and with two policies in one process each message reaches its own policy's function only, and without a connection the warnings reach the standard error stream; with two processes and one failing, both parts end in the same folder.

## Decided

By the owner, on 28 December 2026:

1. **Both parts**, the list of folders and the hook. The channel for messages above follows from this, and from 3 and 4.
2. **A sequence number in the manifest**, and the distance between checkpoints made known.
3. **abm-io may delete its own failed `.tmp`**, that file only, **with a log**.
4. **When a folder cannot be read at restart, abm-io waits and issues a warning**, up to a time limit, since waiting has a
   cost. The warning says that there is a limit, which one, and how to change it. The proposal had been to refuse at once.
5. **The part for a single process is built first**, on `main`, and released with 0.6.0. The part for many processes needs the
   transport interface of 0.6.0 (#84).
6. **Messages are connected for each writer, reader and save policy, never once for the whole process** (decided later the same
   day), since one process may hold several simulations.

On 30 December 2026:

7. **Checkpoints without a number are refused, not ordered**, and a run taken over from a save made by other means carries a
   *legacy* label, for reproducibility.

On 1 January 2027, for the save policy:

8. **What a run must remember, such as the highest number, is kept in an object of its own**, one for each simulation, which checks every
   folder at the start.
9. **A damaged or unnumbered `latest` is refused at the start, and passed over with a warning later.**
10. **Folders are created only at the start.** One that disappears during a run counts as failed. Until then `PrepareCheckpoint` was the only
    way, and it creates a missing folder silently: tried on 1 January 2027, a checkpoint saved after its folder had gone was reported as saved,
    with number 1.

On 2 January 2027:

11. **A checkpoint that never became visible may be written over**, recognised by a number that `latest` has not reached. The alternatives were to
    document the refusal and leave it, or to correct it apart from this work. The rule for a folder without `latest` was added in building it: the
    number alone would have allowed visible checkpoints to be written over if `latest` had been lost.

The rest of this note, such as the names, the file `newest` and the 10 minutes, is how these are met, and may change until 0.6.0 is released.
