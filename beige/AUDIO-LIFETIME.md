# Audio merger lifetime

Read when: changing SinkManager stream teardown, merger workers, audio restart or imported plugin compatibility.

## Quit failure

The supplied 1.3.48 report is a normal application quit. The main thread is inside DAB's audio producer destructor during `ModuleManager::shutdown()`. A `merger.rd` thread aborts while locking the merger's mutex. The old merger detached its input readers; stopping or deleting the processing block did not join them. A bound merger could have readers even if its processing block had never started. DAB's disabled audio stream reaches exactly that state.

A gated input reproducer releases a successful read after deleting the merger and triggers `mutex lock failed: Invalid argument`. The regression independently fails because the owner returns without stopping/joining its reader. Short standalone DAB quits on the old host did not reproduce the long-session timing; do not claim that they did. An initial QA profile omitted the private DAB module and is excluded from crash evidence.

## Ownership contract

- Binding creates a reader owned by a core sidecar. Never detach a merger reader.
- Unbinding stops and joins that reader before removing the input reference. The caller can then destroy its input safely.
- Stopping joins readers and the processing worker. Restart creates fresh readers and resets the processing state.
- `unbindAll()` also retires readers when processing never started. Host stream unregister calls it while both owner and producer still exist, before audio rewind storage and the sink are released.
- Lock the input list during changes and processing. Guard wake/stop flags with the condition-variable mutex and wait on a predicate, so a notification before the wait is retained.
- Limit each input queue to 65,536 samples. If an unconsumed input outruns processing, retain its newest samples rather than growing without bound. This is about 512 KiB of stereo sample storage per input.

`Merger`, `SecondaryStream`, `SinkManager::Stream` and their existing member layouts remain unchanged. Worker handles and cancellation state live in `merger_workers.cpp`. The ABI comparison now also checks the merger and secondary-stream sizes against the pinned Brown headers.

## Imported plugin methods

The existing DAB binary contains private copies of the old merger virtual methods. Layout compatibility alone cannot replace those methods. A first corrected-host integration exposed intermittent loss of DAB audio after disable/enable because it still reached the old virtual lifecycle.

Host `SinkManager::Stream::start/stop` therefore calls nonvirtual `startManaged/stopManaged`. Those explicitly select the current host implementation and its processing loop, bypassing old private vtables. Unregister uses the same managed stop before joining any remaining readers. The legacy-vtable regression deliberately supplies obsolete overrides and checks that host control bypasses them. Do not replace these calls with ordinary virtual `start/stop` merely because source-built modules pass.

The DAB binary and its decoding algorithm do not need replacement. Keep testing that exact imported binary, not just a rebuilt approximation of it.

## Checks

`beige_merger_lifetime` and its AddressSanitizer variant cover never-started destruction, unbind completion, bounded backlog, repeated audio stop/start and old-vtable bypass. The focused abort reproducer must also exit cleanly with the corrected header/core.

Run packaged integration with a new empty work directory:

```sh
python3 beige/tests/dab_shutdown_smoke.py \
  --app build-beige/SDR++Beige.app \
  --plugin '/absolute/path/to/the/imported/dab_decoder.dylib' \
  --work /tmp/beige-dab-new --cycles 8
```

Disabled cases exercise never-started audio teardown. Enabled cases verify audio advances after repeated disable/enable operations. Each process must exit zero, and the imported plugin's hash must remain unchanged. Keep the existing TETRA/early-exit shutdown smoke, actual-tone IQ replay/Recorder isolation checks and audio rewind/export smoke. Finish with the full normal plugin profile receiving from the RTL-SDR, then use the native application Quit command and verify clean exit and unchanged preferences.

These checks cover the identified ownership fault and regression paths. They do not prove that every plugin or arbitrarily long session is crash-free.
