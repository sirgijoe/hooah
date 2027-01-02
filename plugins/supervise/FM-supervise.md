# FM-supervise

`use supervise` runs a worker program and starts it again after a fault. A fault ends the whole process and nothing catches it inside, so the parent restarts the worker. Needs `proc`, `net`, `signal`, `clock`.

```
use supervise

rule main(sys) fails Text
    id = sys.net.listen("127.0.0.1:8080").or_err("cannot listen")?
    spec = supervise.spec("./server", ["127.0.0.1:8080"])
    spec = supervise.keep_listening(spec, sys.net, id)
    stop = sys.signals
    sup = supervise.start(spec)
    while not sup.done
        t = supervise.step(sys.proc, stop, sys.clock, sup, 100)
        sup = t.supervisor
        sys.out.write_bytes(t.output)
        each e from t.events
            sys.warn("supervise: " + supervise.event_text(e))
        end
    end
    sys.exit(sup.code)
end
```

- `spec(program, args)` -> `Spec`; change it with `with_cwd(s, dir)`, `with_delays(s, first_ms, max_ms)` (default 100 and 30000; each restart doubles the delay), `with_limit(s, max_restarts, stable_ms)` (default 10 restarts in a row; a worker that stayed up `stable_ms`, 60000, starts the count again), `with_grace(s, ms)` (default 10000).
- `start(spec)` -> `Supervisor`; `step(runner, stop, clock, sup, ms)` -> `Step` (`.supervisor`, `.output Bytes`, `.events [Event]`): starts the worker when one is due, waits up to `ms`, passes a stop on. Loop until `sup.done`: after an end with 0 (not restarted), at the limit, or after a stop. `sup.code` is the parent's exit code: the last worker's, 137 for a killed one, 127 for one that could not be started. `is_waiting(sup)`, `event_text(e)`.
- `Event`: `Started(attempt)`, `CannotStart(why)`, `Exited(code)`, `Restarting(delay_ms)`, `GaveUp(restarts)`, `Stopping(reason)`, `Killed(after_ms)`, `Stopped`.
- A stop request is passed on with `runner.ask_stop` (SIGINT stays SIGINT, else SIGTERM); a worker that has not ended after the grace time is killed. A worker should watch `sys.signals` and end with 0. Windows: only a worker that reads `sys.signals` can be asked; another is ended at once.
- `keep_listening(spec, n, id)`: the parent keeps the listening port, so a client that comes during a restart waits instead of being refused. The worker calls `n.listen` (or `httpd.start`) with **the same address text** and gets the parent's socket. The parent must not `accept` on it. Other programs the parent starts afterwards can take it over too.
- The parent itself is not restarted: leave that to the system's service manager. Tested on Linux; not on Windows or macOS.
