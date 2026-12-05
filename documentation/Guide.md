# ScriptHost guide

ScriptHost lets the user of an application, the application itself, or another program run small JavaScript programs inside the application, against methods the application defines.

## What it is for

"Do this for every object." Without scripts, every object needs a command of its own: one click, one remote call, one request. With a script the loop is written once:

```js
const changed = [];
for (const id of db.listObjects()) {
    const object = db.readObject(id);
    if (object.year < args.before) {
        db.setProperty(id, "status", "archived");
        changed.push(object.name);
    }
}
return { archived: changed.length, first: changed.slice(0, 5) };
```

The calls happen inside the application. Whoever started the script gets back only what it returns.

## Setting it up

```cpp
#include "ScriptHost.h"

auto* engine = new ScriptHost::ScriptEngine(this);

ScriptHost::ScriptMethod read("db.readObject");
read.setDescription("Reads one object of the project.")
    .addParameter("id", "string", "Object id")
    .setReturns("object", "The object", QJsonObject{{"id", "a1"}, {"name", "Pump"}, {"year", 2019}})
    .setReadOnly(true)
    .setGroup("Database");
engine->registerMethod(read, [this](const QJsonObject& args) -> QJsonValue {
    const QString id = args["id"].toString();
    if (!m_db.contains(id))
        throw ScriptHost::ScriptError("no object '" + id + "'");   // the script gets an exception
    return m_db.object(id);
});

engine->run("return db.readObject('a1').name;", {}, [](const QJsonObject& result) { ... });
```

`examples/LibraryExample` is a complete application: an inventory table with its methods, saved scripts, the Scripts window, the editor, a requested run, a stock monitor that runs until it is stopped, an input logger that reacts to keys and clicks, a canvas with a script that highlights a widget and a small paddle game, and three scripts that print, rearrange and extend the window through `ui` (see [Examples](#examples)), in the order an application sets them up. `examples/ConsoleExample` is the engine alone in a `QCoreApplication`, its script's lines printed to stdout.

### Two libraries

| Library | Qt modules | Include | Contains |
|---|---|---|---|
| `ScriptHost` | Core, Qml | `ScriptHost.h` | `ScriptEngine`, `ScriptMethod`, `ScriptLibrary`, `ScriptExtension`: everything to run scripts |
| `ScriptHostWidgets` | Core, Qml, Gui, Widgets | `ScriptHostWidgets.h` (includes `ScriptHost.h`) | `ScriptsWidget`, `ScriptEditorDialog` with its debugger, the approval dialog (`useApprovalDialog`), keys and mouse for scripts (`forwardInput`), drawing for scripts (`attachCanvas`, `ScriptCanvas`), the application's widgets for scripts (`exposeWidgets`, `ScriptUi`) |

A program without windows - a service, a command-line tool - links the engine alone and needs neither Qt Gui nor Qt Widgets. In a project built from the same CMake template, `ScriptHost.cmake` in the `dependencies/` folder links both libraries; for the engine alone, set this before it is included:

```cmake
set(SCRIPTHOST_ENGINE_ONLY ON)
```

The targets are `ScriptHost_shared` / `ScriptHost_static` and `ScriptHostWidgets_shared` / `ScriptHostWidgets_static`.

## The methods a script can call

A script can call exactly what the application registers, and the built-in methods below. The JavaScript engine has no file, network or process access of its own.

### Defining a method

| Call | Meaning |
|---|---|
| `ScriptMethod("db.readObject")` | `space.name` is a function of the object `space`; a plain `name` is a global function |
| `setDescription(text)` | What it does |
| `addParameter(name, type, description, required = true, enumValues = {})` | Types: `string`, `integer`, `number`, `boolean`, `array`, `object`. Optional parameters last |
| `addRawParameter(name, schema, required = true)` | The parameter's JSON schema, as given |
| `setRange(name, min, max)`, `setDefault(name, value)` | Checked and applied before the handler runs |
| `setReturns(type, description, example)` | The example gives the return type its shape, and is what a dry run answers |
| `setReadOnly(true)` | The method only reads: it is really called in a dry run, and a script that calls nothing else counts as a reading script when it comes to approval |
| `setGroup(name)` | For the Methods list and for switching whole groups |
| `setMaxCallsPerRun(n)` | At most `n` calls of this method in one run. For methods that are expensive. 0 (default): only the engine's limit applies |

A parameter is required unless `required` is passed as `false`: `addParameter` and `addRawParameter` default to `required = true`. Other libraries (QtLLM, for one) default the other way; pass the flag explicitly when porting definitions.

In a script, arguments are positional in the order the parameters were added: `db.readObject("a1")`. A single object is taken as named arguments: `db.setProperty({id: "a1", name: "status", value: "archived"})`.

There is one exception: when the method's first parameter has the type `object`, a single object is that first argument, and the other parameters are left out. `ui.create({class: "QLabel"})` passes the spec. Such a method cannot take named arguments, so its arguments are passed in order. **Changed in 2.3.0:** before, this held only for a method with no other parameter. A method with an `object` first parameter and more parameters took a single object as named arguments.

Every call is checked against the definition first. `"5"` for a number is repaired, an enum's spelling is normalised, defaults are applied. A call that does not fit never reaches the handler; the script gets an exception that names the problem and the signature:

```
db.setProperty: 'value' is missing. Signature: db.setProperty(id: string, name: string, value: string): object
```

### Methods defined by a JSON schema

An interface that is described by a JSON schema already (a command set, a plugin API) does not need to be written again with `addParameter`:

```cpp
const QJsonObject schema = QJsonDocument::fromJson(R"({
    "type": "object",
    "properties": {
        "a": {"type": "number", "description": "First"},
        "b": {"type": "string"}
    },
    "required": ["a"]
})").object();

auto add = ScriptHost::ScriptMethod::fromSchema("calc.add", schema);
add.setDescription("Adds.").setReturns("number");
engine->registerMethod(add, [](const QJsonObject& args) -> QJsonValue { ... });
```

Such a method takes one object: `calc.add({a: 1, b: "x"})`. Its signature reads `calc.add(args: { a: number, b?: string }): number`. The object is checked like the arguments of any other method: types, enums, ranges, required properties. A property the schema does not name is an error (`unknown parameter 'c'; there are: a, b`, with a "did you mean" where one is close). The properties are listed in alphabetical order.

### Handlers

```cpp
engine->registerMethod(method, [](const QJsonObject& args) -> QJsonValue { ... });
engine->registerAsyncMethod(method, [](const QJsonObject& args, ScriptHost::ScriptCompletion done) {
    startSomething(args, [done](const QJsonValue& result) { done.finish(result); });   // or done.fail("why")
});
```

Handlers run on the thread of the engine (the GUI thread) and may touch widgets and application data. The script runs on a thread of its own and waits; the application stays responsive. To fail a call, throw `ScriptHost::ScriptError` (or call `done.fail`). An asynchronous handler returns at once; `ScriptCompletion` can be copied and called from any thread, and only its first call counts.

`done.fail(message, details)` puts the properties of the `details` object on the `Error` the script catches, besides its message - `e.reason`, `e.code` - so a script can tell failures apart without reading the text (`message`, `name` and `stack` are not overwritten):

```cpp
done.fail("the server refused", QJsonObject{{"reason", "rate_limited"}, {"code", 429}});
// in the script: try { net.fetch(url); } catch (e) { if (e.reason === "rate_limited") sleep(1000); }
```

`done.isCancelled()` turns true once the run that made the call was stopped - `stop()`, a limit, the engine going away. Nobody waits for the answer then; a handler working on a long job, on a thread of its own, checks it and gives up.

Registering a name again replaces the method; `unregisterMethod(name)` removes it.

### Built-in methods

| Method | |
|---|---|
| `log(...values)` | A line in the script log, the values joined by spaces: shown in the editor and the Runs list, signal `runLog`, the output device (see [Output](#output)); the last lines go back with the result |
| `print(...values)`, `console.log(...values)` | The same as `log` |
| `__log(...values)` | The same as `log`, under a name a script does not use for its own variables: a script that declares a variable `log` hides the built-in, `__log` still reaches it |
| `progress(done, total, text)` | Signal `runProgress`, for a status line of the application |
| `sleep(ms)` | Waits; the application stays responsive. `stop()` ends the wait |
| `pause(label)` | Stops in the debugger; does nothing otherwise |
| `setTimeout(fn, ms, ...args)` | Calls `fn(...args)` once, after `ms` milliseconds. Returns the timer's number |
| `setInterval(fn, ms, ...args)` | Calls `fn(...args)` every `ms` milliseconds (at least 1). Returns the timer's number |
| `clearTimeout(id)`, `clearInterval(id)` | Cancels a timer; a timer's function may cancel its own |
| `on(name, fn)` | Calls `fn(data)` for each event `name` the application posts, once the body has returned. See [Events](#events-keys-mouse-and-your-own) |
| `off(name, fn)`, `off(name)` | Removes `fn` as a handler of `name`; without `fn`, every handler of `name` |
| `args` | The arguments of the run |

The built-ins are not method calls: they do not count toward `maxCalls` and are not listed in `calls`. A timer or an event handler keeps the run going after the script's end; see [Timers](#timers-scripts-that-run-on) and [Events](#events-keys-mouse-and-your-own).

`input.mouse()` - where the pointer is - is no built-in: `forwardInput()` registers it as a read-only method (group `Input`), and like any method it counts as a call.

### Switching methods on and off

```cpp
engine->setMethodEnabled("db.deleteObject", false);
engine->setMethodGroupEnabled("Database", false);              // a method's own setting wins
engine->setMethodUserConfigurable("db.deleteObject", false);   // the user cannot switch it either
```

These settings are by name and durable: they may be set before the method is registered and survive registering it again. A disabled method is not in the definition, and a script that uses it is rejected before it runs. The built-in methods are switched the same way (`"log"`, `"sleep"`, `"setInterval"`). Extensions and their members have switches of their own; [Switching functions off](#switching-functions-off) has them all in one table.

## The definition

`apiDefinition(query)` renders the enabled methods as TypeScript declarations:

```ts
// Methods a script can call. Calls are synchronous; a failing call throws.
declare namespace db {
  /** Reads one object of the project. Read-only.
   *  @param id Object id
   *  @returns The object */
  function readObject(id: string): { id: string, name: string, year: number };
}
```

The user sees it in the reference pane of the script editor. A program that writes scripts (a remote client, an assistant) can be given the same text. Without a query it is everything, or an index with one line per method when the text is longer than `setApiBudgetChars()` (default 6000; 0 means no limit). With a query (a method name, a namespace, keywords) it is the matching declarations. The declarations of [extensions](#extensions-objects-of-your-own) follow the methods'; with a query, an extension comes whole when its name or a word of its declaration matches - `apiDefinition("gfx")` is the whole canvas API, which is longer than the default budget on its own.

## Running a script

```cpp
ScriptHost::ScriptEngine::RunOptions options;
options.name = "Archive outdated objects";   // for the record
options.args = QJsonObject{{"before", 2015}};
options.dryRun = true;
const ScriptHost::ScriptEngine::RunId id =
    engine->run(code, options, [](const QJsonObject& result) { ... });

const ScriptHost::ScriptEngine::Check check = engine->check(code);   // compiles? uses only what exists?
```

`run()` is the application's own decision: it needs no approval and works while requested runs are switched off. It returns the new run's `RunId`, or 0 when the run cannot start - then the callback has been called already, with an error of phase `unavailable` (see [Several runs at once](#several-runs-at-once)).

A run passes three stages. The first two execute nothing.

| Stage | Checks | Error |
|---|---|---|
| Syntax | The code compiles | `{"status":"error","phase":"syntax","line":7,"message":"Expected token `)'"}` |
| Check | Every `space.method` in the source exists and is enabled | `{"status":"error","phase":"check","line":3,"message":"no method 'db.readObjekt'","did_you_mean":"db.readObject"}` |
| Run | Arguments per call; whatever the script throws | `{"status":"error","phase":"runtime","line":12,"message":"db.setProperty: ... Signature: db.setProperty(...)","calls":{...}}` |

Other outcomes:

```json
{"status":"ok","result":{"archived":312},"calls":{"db.readObject":1000,"db.setProperty":312},"duration_ms":4210,"log":["..."]}
{"status":"error","phase":"limit","message":"stopped after 5000 method calls (the limit)","calls":{...}}
{"status":"error","phase":"limit","message":"stopped after 3 calls of net.sendMail (its limit)","calls":{...}}
{"status":"error","phase":"cancelled","message":"the script was stopped"}
```

A script that fails half way leaves its changes; `calls` says how many calls of which method were made. There is no rollback.

### Several runs at once

Every run has a thread, limits and counts of its own; up to `Limits::maxConcurrentRuns` of them go on at the same time. A `RunId` names one run of the engine: a number counting up from 1, never reused; 0 means none.

| `ScriptEngine` | |
|---|---|
| `run(code, options, done)` | Starts a run; its id, or 0 when it could not start |
| `isRunning(id)`, `isRunning()` | That run is active; any run is |
| `activeRuns()` | The ids of the active runs, oldest first |
| `activeRun(id)` | The `RunRecord` of an active run so far (`id`, `started`, `name`, `code`, `args`, ...) without a result. One with `id` 0 when the run is not active |
| `isExternalRun(id)` | The run is active and was started through `requestRun()` |
| `stop(id)`, `stopAll()` | See [Stopping](#stopping) |

Every `run*` signal names its run first (see [Signals](#signals)), so a window that shows one run picks its own by id.

A run beyond the cap does not start and is not queued:

```json
{"status":"error","phase":"unavailable","message":"the limit of 8 scripts running at once is reached; wait for one to finish"}
```

Only one run at a time can be in the debugger (`RunOptions::debug`). A second debug run fails the same way, with `another script runs in the debugger; stop it first`. Runs that are not debugged go on beside it.

The method handlers of all runs are called on the engine's thread, one at a time.

### Timers: scripts that run on

```js
let last = null;
setInterval(() => {
    const low = inventory.list().filter(entry => entry.quantity < 50).map(entry => entry.item);
    const now = low.join(", ");
    if (now !== last)
        print("low:", now || "nothing");
    last = now;
}, 5000);
return "monitoring";
```

The script's body runs first; what it returns is the run's `result`. Then the run waits for its timers and calls each one when it is due, on the script's thread, one after the other. Event handlers (`on`) are called the same way, between the timers. The run ends

- when no timer and no event handler is left (every `setTimeout` fired or cleared, every `setInterval` cleared, every handler removed with `off`) and no [extension](#extensions-objects-of-your-own) keeps it (`gfx.onFrame` does, until `gfx.offFrame`): with the result of the body, `duration_ms` counting the whole time;
- when it is stopped (phase `cancelled`) or reaches its time limit (phase `limit`): what the body returned is lost;
- when a timer's function or an event handler throws: phase `runtime`, with the line.

`check()` knows the timer functions and `apiDefinition()` declares them. A timer's function calls methods like the body does, and those calls count toward the limits.

### Running until stopped

The engine's `Limits` end every run after 5 minutes or 5000 method calls by default - a monitor with an interval timer would be cut off. For a run of its own the application chooses other limits:

```cpp
ScriptHost::ScriptEngine::RunOptions options;
options.name = "Stock monitor";
options.timeoutMs = 0;   // -1 (default): Limits::timeoutMs; 0: no limit; > 0: this many ms
options.maxCalls  = 0;   // -1 (default): Limits::maxCalls;  0: no limit; > 0: this many calls
const ScriptHost::ScriptEngine::RunId id = engine->run(code, options, done);
```

`requestRun()` always applies the engine's `Limits`: a request comes from outside the application and cannot lift them. The script editor uses them too.

A run that never ends does not grow: it keeps only the latest `maxLogLines` lines of its log (see [Limits](#limits)).

### Stopping

`stop(id)` ends one run, `stopAll()` every run. The run ends soon - also while it sleeps (`sleep`), waits for a timer or for an asynchronous method, or loops in JavaScript without calling anything (`while (true) {}`). `try` / `catch` in the script cannot hold it. Its result:

```json
{"status":"error","phase":"cancelled","message":"the script was stopped"}
```

Other runs go on. What the script changed before stays changed.

**With a Debug build of Qt** (seen with Qt 5.15.2 and 6.11.1), a stop that lands inside a `try` block of the script can trip Qt's assertion `"hasException"` in `qv4engine.cpp` and end the application. It takes a function that Qt has compiled because it runs often, such as a frame handler or a timer's function, busy inside its own `try` / `catch` when the stop comes. This is a limit of Qt: Release builds of Qt are not affected, and ScriptHost's own code around the script's callbacks has no `try`.

In the widgets: the Runs tab of the Scripts window lists the active runs, each with a Stop button - a selected one shows its run id, arguments, code and its log as it is written; the editor's Stop button stops only the run that editor started, and closing the editor stops it.

### The language

The script runs in Qt's `QJSEngine`: on Qt 5.15 that is ECMAScript 2016 with `let` / `const`, arrow functions, `for...of`, template strings, destructuring, `Map` / `Set`. Not available there: `async` / `await`, optional chaining (`?.`), object spread. The script is the body of a function: `return` hands back the result. It runs in strict mode.

### Dry run

With `dryRun`, read-only methods run for real and every other call is recorded and answered with the method's return example:

```json
{"status":"ok","dry_run":true,"result":4,
 "would_call":{"db.setProperty":{"count":312,"first_arguments":[["a1","status","archived"], ...]}}}
```

## Limits

```cpp
ScriptHost::ScriptEngine::Limits limits;
limits.timeoutMs         = 300000;   // whole run, timers included; not applied in the debugger; 0 = none
limits.maxCalls          = 5000;     // method calls per run; 0 = none
limits.maxLogLines       = 200;      // the latest lines a run keeps of its log
limits.maxConcurrentRuns = 8;        // runs at the same time; 0 = no limit
limits.maxQueuedEvents   = 1000;     // events waiting per run; the oldest dropped when full; 0 = no limit
limits.maxMemoryMb       = 0;        // best effort, see below; 0 = no limit
engine->setLimits(limits);
```

`maxMemoryMb` is a safety net, not a heap limit: QJSEngine has no limit of its own. Every 50 ms the engine reads how much memory the process uses (Windows: private bytes, Linux: the resident set) and stops a run once the process has grown by more than `maxMemoryMb` since the run started, with phase `limit` and `the script used more than 64 MB of memory and was stopped`. It counts the whole process - other runs and the application too - and a script that allocates fast gets somewhat further than the limit before the next check. On other systems it does nothing.

`timeoutMs` and `maxCalls` apply to every run that does not choose its own (`RunOptions::timeoutMs`, `maxCalls`; see [Running until stopped](#running-until-stopped)). `ScriptMethod::setMaxCallsPerRun(n)` limits one method on top of that. Every run counts for itself, from zero. `maxLogLines` and `maxQueuedEvents` hold for every run, requested ones included.

A script that waits, sleeps or loops without calling anything is stopped by the time limit; `try` / `catch` in the script cannot swallow that.

Every log line reaches `runLog` and the output device as it is written. A run keeps the latest `maxLogLines` of them, so one that runs for days does not grow; its result's `log` holds the last of those (at most 20, each cut to 300 characters), and `log_lines` the number written in all when that is more.

## Output

`log(...)`, `print(...)` and `console.log(...)` write the same kind of line. Besides the signal `runLog(id, text)`, the lines of all runs can go to any `QIODevice` - stdout, a file, a socket:

```cpp
QFile out;
out.open(stdout, QIODevice::WriteOnly);
engine->setOutput(&out);
```

```
[Stock monitor] low: Nuts, Hinges
[#7] a line of a run without a name
```

Each line is `[<RunOptions::name, or #<RunId> when the run has no name>] <text>` and a newline, in UTF-8, written on the engine's thread; a `QFileDevice` is flushed after each line. The engine does not own the device: the application opens it, keeps it alive and closes it. A device that is deleted is dropped; `setOutput(nullptr)` (the default) writes nowhere. `output()` returns the device.

## Events: keys, mouse and your own

A script can react to what happens in the application while it runs: keys, mouse clicks, or events the application posts itself - a tick, a sensor value, a message that came in.

```js
// the script
on('key', event => {
    if (event.type === 'down' && event.key === 'Space')
        print('jump');
});
on('sensor', data => print('temperature', data.temperature));
return 'listening';
```

```cpp
// the application
engine->postEvent("sensor", QJsonObject{{"temperature", 21.5}});
```

`on(name, fn)` subscribes, `off(name, fn)` removes one handler, `off(name)` every handler of the name. `postEvent(name, data)` hands `data` to every active run that has a handler for `name`; `postEvent(id, name, data)` to the one run `id`. A run without a handler for the name does not get the event - not later either, when it subscribes after it was posted. The handler gets `data` as a plain object. `postEvent()` is called on the engine's thread, like the rest of the engine.

### When events arrive

**Events are delivered only after the script's body has returned** - between timers, the way timer functions run. They do not arrive while the body is still running: not during `sleep()`, not inside a loop. An event posted then (after `on()`) waits in the run's queue until the body has returned.

The right pattern: register the handlers, do periodic work with `setInterval`, and return.

```js
let x = 0, speed = 0;
on('key', event => {
    if (event.key === 'Left')  speed = event.type === 'down' ? -1 : 0;
    if (event.key === 'Right') speed = event.type === 'down' ? 1 : 0;
});
setInterval(() => {             // the per-frame work
    x += speed;
    game.moveTo(x);
}, 16);
return 'running';               // now the events come
```

The wrong pattern - the handler never runs, as the body never returns:

```js
on('key', event => { speed = 1; });
while (true) {                  // events wait until the body returns: never
    game.moveTo(x += speed);
    sleep(16);
}
```

Events are delivered in the order they were posted, ahead of timers that are due - but a due timer waits for at most 64 events, then the due timers run before the next event. The callbacks an [extension](#extensions-objects-of-your-own) schedules (the frames of `gfx.onFrame`, for one) wait in the same way and count toward those 64; while events and such callbacks both wait, they take turns, so a busy frame loop cannot hold back keys and clicks. Each run calls its handlers on its own thread, one at a time. An event is not a method call: it does not count toward `maxCalls` and is not listed in `calls` - but what a handler calls is, and so is `input.mouse()`. An exception thrown in a handler ends the run with phase `runtime`.

Each run's queue holds at most `Limits::maxQueuedEvents` events (default 1000; 0 = no limit, see [Limits](#limits)). When an application posts faster than the script handles, the oldest waiting event is dropped to make room for the new one. The first drop writes one line to the run's log, `events dropped: queue full (1000)`, and the result carries the count: `"events_dropped": 12`. Mouse moves are not posted (below), so that ordinary input does not fill the queue.

### How long a run with handlers lives

A run with a handler goes on after its body returned, like a run with timers: until `off()` removed its last handler and no timer is left, until it is stopped, or until it reaches its time limit. With the engine's `Limits` that is 5 minutes - an input script meant to run as long as the application does needs the opt-in of [Running until stopped](#running-until-stopped):

```cpp
ScriptHost::ScriptEngine::RunOptions options;
options.name = "Input logger";
options.timeoutMs = 0;          // no time limit
options.maxCalls  = 0;          // no call limit
engine->run(code, options, done);
```

A script ends itself by removing its handlers:

```js
on('key', event => {
    if (event.key === 'Escape') {
        off('key');
        off('mouse');           // no handler and no timer left: the run ends
    }
});
```

### Keys and the mouse: forwardInput

ScriptHostWidgets turns a widget's keys and mouse clicks into events:

```cpp
#include "ScriptHostWidgets.h"

gameView->setFocusPolicy(Qt::StrongFocus);                     // to get keys at all
QObject* forwarder = ScriptHost::forwardInput(engine, gameView);
...
delete forwarder;                                              // to stop forwarding
```

It posts `"key"` and `"mouse"` events and registers the method `input.mouse()`. The forwarder is a child of the widget and goes with it; deleting it stops forwarding, and `input.mouse()` goes with the latest forwarder. The widget sees every event as before: nothing is consumed.

**Focus:** key events arrive only while the forwarded widget - or a child of it that does not handle the key - has the keyboard focus. A plain `QWidget` or `QLabel` takes no focus until `setFocusPolicy(Qt::StrongFocus)`; then a click gives it. In the same way, clicks arrive when they hit the widget itself or a child that does not handle them. A scroll area (item views, text edits, `QGraphicsView`) receives its clicks on its `viewport()`, and an editable view uses the keys itself: a plain widget of its own for the input works best.

`"key"`:

| Field | |
|---|---|
| `type` | `"down"` or `"up"` |
| `key` | The name of the `Qt::Key` without `Key_`: `"A"`, `"1"`, `"Space"`, `"Escape"`, `"Left"`, `"PageUp"`, `"F1"`. Empty for a key Qt has no name for |
| `code` | The `Qt::Key` value, a number |
| `text` | The text the key types: `"a"`, `"A"` with shift; empty for keys that type nothing |
| `modifiers` | The modifiers held, of `"shift"`, `"control"`, `"alt"`, `"meta"` |
| `repeat` | `true` for the repeats of a held key |

`"mouse"`:

| Field | |
|---|---|
| `type` | `"down"`, `"up"`, `"dblclick"` or `"wheel"`. Moves are not posted |
| `button` | The button of this event: `"left"`, `"right"`, `"middle"`, `"back"`, `"forward"`, `"other"`; `"none"` for the wheel |
| `buttons` | The buttons held, by the same names |
| `x`, `y` | Where, in the forwarded widget's coordinates |
| `modifiers` | As for keys |
| `deltaX`, `deltaY` | Wheel only: the angle turned, 120 per notch; `deltaY > 0` away from the user |

A double click comes as `down`, `up`, `dblclick`, `up`.

`input.mouse()` returns where the pointer is now, for scripts that need the position between clicks:

| Field | |
|---|---|
| `x`, `y` | In the forwarded widget's coordinates (of the latest `forwardInput()` call) |
| `inside` | The pointer is over the widget |
| `buttons` | The buttons held |

A run sees the methods there were when it started, so `forwardInput()` comes before the run; while there is no forwarder, `check()` reports `no method 'input.mouse'`.

### Requested runs get no events

A requested run - from `requestRun()`, or any run with `RunOptions::external` - comes from another program. If it could subscribe to `"key"`, it could log everything the user types, passwords included. So **requested runs get no events by default**: their `on(name, ...)` throws, and the run ends with phase `runtime`:

```
the application does not let requested scripts receive 'key' events
```

The application allows event names one by one:

```cpp
engine->allowEventForRequestedRuns("sensor");   // its own, harmless events
engine->allowEventForRequestedRuns("mouse");    // clicks, and input.mouse()
// engine->allowEventForRequestedRuns("key");   // only for a requester trusted with the keyboard
```

`"mouse"` also gates `input.mouse()`: without it, the call throws `the application does not let requested scripts read the mouse`. A run keeps what was allowed when it started; `allowEventForRequestedRuns(name, false)` takes it back for later runs. `isEventAllowedForRequestedRuns(name)` asks.

An allowed name also covers its family. An event name with colons, such as `"ui:7:clicked"`, reaches a requested run when the full name or its first part (`"ui"`) is allowed. So `allowEventForRequestedRuns("ui")` lets requested runs receive [widget signals](#signals-as-events). `isEventAllowedForRequestedRuns()` answers by the same rule. **Changed in 2.3.0:** before, only the exact name counted. An application that allowed `"sensor"` and also posts events named like `"sensor:temperature"` now lets requested runs receive those too.

Method handlers can apply the same rule: `callingRun()` is the run whose call is being handled (0 outside a handler; an asynchronous handler sees it only until it returns; code run by a nested event loop the handler started, such as a dialog's `exec()`, sees 0 or the run of the handler that loop called), and `isExternalRun(callingRun())` tells whether it is a requested one. `isEventAllowedForRun(callingRun(), name)` applies the opt-in as the run's `on()` does: true for a run that is not requested, and for a requested one by what was allowed when it started. `input.mouse()` and `ui.connect()` go by it.

### Events of your own, without widgets

An engine-only application posts what it has. A `QCoreApplication` that reads a sensor:

```cpp
QTimer* poll = new QTimer(&app);
QObject::connect(poll, &QTimer::timeout, [&]() {
    engine.postEvent("sensor", QJsonObject{{"temperature", sensor.read()}});
});
poll->start(1000);
```

```js
let high = 0;
on('sensor', data => {
    if (data.temperature > 30 && ++high === 3)
        print('too hot for three readings');
});
return 'watching';
```

## Drawing over the window: the canvas

ScriptHostWidgets gives scripts a drawing surface over a widget: to point the user at a field, mark what a script found, draw a chart, or run a small game. The application attaches it once:

```cpp
#include "ScriptHostWidgets.h"

ScriptHost::ScriptCanvas* canvas = ScriptHost::attachCanvas(engine, mainWindow);
```

From then on, new runs have the global `gfx`:

```js
gfx.rect(10, 10, 80, 40, {stroke: 'red', width: 2});
gfx.text(50, 30, 'Hello', {fill: '#202020', align: 'center', valign: 'middle'});
gfx.present();
setTimeout(() => {}, 5000);     // the drawing stays while the run does
```

The canvas is a transparent child of the target widget. It covers the target, follows its size, stays above the target's other children, and takes no clicks and no focus: the window works as before. It goes with the target; deleting it detaches it - `gfx` is gone from new runs, and runs that have it draw into nothing. Coordinates are pixels of the target, (0, 0) top left; `gfx.width` and `gfx.height` are its size.

### Frames and layers

`gfx` is immediate mode. The drawing functions record into a frame on the script's own thread - no method calls, no JSON, nothing counted toward `maxCalls`. `present()` hands the frame to the canvas without waiting and starts an empty one.

- **A presented frame stays** on screen until the run presents the next. A highlight drawn once costs nothing after that. A frame that was never presented is never shown.
- **The newest frame wins.** A script that presents faster than the screen can show loses the frames in between, not time.
- **Each run has a layer**, painted in the order the runs started (a later run on top). The layer goes when the run ends - finished, stopped, failed or at a limit. To keep a drawing up, the script stays alive: a timer, an `on()` handler or `gfx.onFrame`.
- **The transform and `gfx.style()` stay** from one frame to the next, like a canvas in a browser. `gfx.clear()` empties the frame being drawn and keeps them; `save()` / `restore()` or `resetTransform()` put them back.
- Only what changed is repainted: the area of the run's old and new frame.

On a resize every run with a handler gets the event `"resize"` `{width, height}`.

### The functions

`style` is always optional; what it leaves out comes from `gfx.style()`. The full list with types is in `apiDefinition("gfx")`.

| Function | |
|---|---|
| `clear()` | Empties the frame being drawn; what is on screen stays until `present()` |
| `style(style?)` | The defaults for what follows; without an argument the built-in ones. It replaces the defaults; it does not add to them |
| `save()`, `restore()` | Keeps the transform and `gfx.style()` until `restore()` |
| `translate(x, y)`, `rotate(radians)`, `scale(x, y?)`, `resetTransform()` | The transform of what follows; `rotate` turns clockwise |
| `rect(x, y, w, h, style?)`, `roundedRect(x, y, w, h, radius, style?)` | |
| `circle(cx, cy, r, style?)`, `ellipse(cx, cy, rx, ry, style?)` | |
| `line(x1, y1, x2, y2, style?)` | |
| `arrow(x1, y1, x2, y2, style?)` | The head at (x2, y2), in the stroke colour; `head` sets its length |
| `polyline(points, style?)`, `polygon(points, style?)` | `points`: `[x0, y0, x1, y1, ...]`; a polygon is closed |
| `text(x, y, text, style?)` | One line, at (x, y) placed by `align` / `valign`. Its colour is `fill`, else `stroke` |
| `rects(values, style?)`, `circles(values, style?)`, `lines(values, style?)` | Many of one style: `[x, y, w, h, ...]`, `[cx, cy, r, ...]`, `[x1, y1, x2, y2, ...]` |
| `path()` | A path to build: `moveTo`, `lineTo`, `quadTo`, `cubicTo`, `arc`, `close`, then `draw(style?)` |
| `linearGradient(x0, y0, x1, y1, stops)`, `radialGradient(cx, cy, r, stops, fx?, fy?)` | A gradient for a style's `fill`. `stops`: `[[0, 'red'], [1, 'blue']]` |
| `image(name, x, y, w?, h?, source?, style?)`, `imageSize(name)` | An image of the application; see [Images](#images) |
| `widget(objectName)` | A handle to draw on a widget; see [Shapes on widgets](#shapes-on-widgets) |
| `widgetRect(objectName)` | Where the widget is now: `{x, y, width, height}`, or `null` when it is missing or hidden |
| `onFrame(fn)`, `offFrame()` | `fn(dt)` once per screen refresh; see [The frame loop](#the-frame-loop) |
| `measureText(text, font?)` | `{width, height, ascent, descent}`; without a font, `gfx.style()`'s |
| `pointInRect`, `pointInCircle`, `rectsOverlap`, `circlesOverlap`, `ease`, `tween` | For games; see [Helpers](#helpers) |
| `draw.<name>(...)` | A drawing function of the application; see [Drawing functions of the application](#drawing-functions-of-the-application) |
| `present()` | Shows the frame drawn since the last `present()` and starts an empty one. Does not wait |
| `width`, `height` | The canvas size in pixels |

A wrong argument throws in the script, with the function's name: `gfx.rect: expects numbers`, `gfx.line: the style's dash is one of solid, dash, dot, dashDot`. Uncaught, the run ends with phase `runtime`.

### Styles

| Key | |
|---|---|
| `stroke` | The outline colour: `"#rrggbb"`, `"#aarrggbb"`, a CSS name (`"red"`) or `"none"`. Default black |
| `fill` | A colour as for `stroke`, or a gradient. Default none |
| `width` | Outline width; 0: no outline. Default 1 |
| `dash` | `"solid"` (default), `"dash"`, `"dot"`, `"dashDot"` |
| `opacity` | 0..1 |
| `head` | Arrow head length; default 4 x `width`, at least 8 |
| `padding` | Space around a widget the shape is drawn on |
| `font` | `{family, size, bold, italic}`; `size` in pixels, default 14 |
| `align` | Where text's x is: `"left"` (default), `"center"`, `"right"` |
| `valign` | Where text's y is: `"top"` (default), `"middle"`, `"bottom"`, `"baseline"` |

An unknown key throws (`gfx.rect: unknown style 'colour'`).

### Transforms and paths

```js
gfx.save();
gfx.translate(100, 50);
gfx.rotate(Math.PI / 4);                        // radians, clockwise
gfx.rect(-20, -10, 40, 20, {fill: 'teal', stroke: 'none'});
gfx.restore();

gfx.path()
   .moveTo(10, 100).lineTo(60, 100).quadTo(80, 60, 100, 100)
   .arc(140, 100, 20, Math.PI, 0)               // start and end angle, clockwise from 3 o'clock
   .close()
   .draw({fill: '#ffe0a0', stroke: '#a06000'});
```

`arc(cx, cy, r, start, end, counterclockwise?)` works as in a browser canvas: a line joins it to the current point. A path can be drawn again.

### Gradients

```js
const sky = gfx.linearGradient(0, 0, 0, gfx.height, [[0, '#a0c8ff'], [1, 'white']]);
gfx.rect(0, 0, gfx.width, gfx.height, {fill: sky, stroke: 'none'});
gfx.circle(80, 80, 30, {fill: gfx.radialGradient(80, 80, 30, [[0, 'yellow'], [1, 'orange']])});
```

A gradient is frozen when it is made. Make it once and use it in many frames; a new one each frame is read again each frame.

### Images

Scripts read no files. The application adds the images they may draw, by name:

```cpp
canvas->addImage("ship", QImage(":/sprites/ship.png"));
canvas->addImage("tiles", QImage(":/sprites/tiles.png"));
```

```js
gfx.image('ship', x, y);                                      // at its size
gfx.image('ship', x, y, 64, 32);                              // scaled
gfx.image('tiles', x, y, 16, 16, {sx: 32, sy: 0, sw: 16, sh: 16});   // a sprite of a sheet
const size = gfx.imageSize('ship');                           // {width, height}, or null
```

An unknown name throws (`gfx.image: no image 'x'`). The style's `opacity` applies. `removeImage(name)` takes one back; `images()` lists them. Replacing or removing one repaints the canvas.

### Shapes on widgets

A shape can be drawn on a widget of the target instead of at numbers. It then follows the widget:

```js
const field = gfx.widget('customerName');                     // a widget's objectName
gfx.roundedRect(field, 6, {stroke: 'red', width: 3, padding: 4});
gfx.arrow(400, 40, field, {stroke: 'red', width: 3});
gfx.text(field, 'required', {fill: 'red', align: 'right', valign: 'bottom'});
gfx.present();
```

`rect`, `roundedRect`, `ellipse` and `text` take a widget in place of the numbers; `arrow` takes one for either end or both (`arrow(x1, y1, w)`, `arrow(w, x2, y2)`, `arrow(w1, w2)`), and ends on the widget's edge. Text is placed inside the widget by `align` / `valign`. `padding` widens the widget's rectangle.

The rules:

- The widget is the first descendant of the target with that `objectName`. It is looked up on the GUI thread, when the frame is shown.
- Where it is, is worked out on the GUI thread, from where the widget is now: the shape follows moves, resizes, splitters and scrolling without a new `present()`. Only the layers that have a shape on that widget are repainted.
- While the widget is hidden or missing, the shape is not drawn; it comes back when the widget does. A widget that first appears after the frame was presented shows at the run's next `present()`.
- Shapes on widgets ignore the transform.
- `gfx.widgetRect(name)` returns the rectangle at the moment of the call. It asks the GUI thread and waits for the answer: call it once, or on `"resize"`, not for every frame.

### Item anchors

A shape can also sit on a part of a widget: a table cell, a tab, a slider's handle, a word in a field. In place of the widget comes an object: the widget, by objectName or by an id from `ui`, and the item's `ref` as [`ui.items()`](#items-and-their-refs) gives it:

```js
const cell = {widget: 'inventoryTable', row: 4, column: 1};
gfx.rect(cell, {stroke: 'red', width: 3});
gfx.text({widget: 'mainTabs', index: 2}, '!', {fill: 'red', align: 'right'});
gfx.rect({widget: 'customerName', text: {from: 0, to: 5}}, {fill: '#40ffd000'});
gfx.present();
```

| Anchor | On |
|---|---|
| `{widget, row, column}` | A cell of a table or a view; `{widget, row}` a row of a list |
| `{widget, path, column}` | An item of a tree: `path` is the row, then the row below, ... |
| `{widget, section}` | A section of a header |
| `{widget, index}` | A tab, a toolbox page's button, an action of a menu or tool bar; in a `QGraphicsView`, the graphics item with that id |
| `{widget, part}` | A part the style draws: `"handle"`, `"up"`, `"vertical.slider"`, ... |
| `{widget, text: {from, to}}` | A range of the widget's text, as [`ui.textGeometry()`](#text) finds it. A range over several lines gets one shape around all of them |
| `{widget, at: {x, y}}` | A point in the widget's coordinates (1 x 1). On a scroll area's content widget it scrolls with the content |
| `{widget, rect: {x, y, width, height}}` | A rectangle in the widget's coordinates |
| `{widget, marker: 3}`, ... | An item of the application's own widgets: see [Anchors for the application](#anchors-for-the-application) |
| `{widget}` | The whole widget, as `gfx.widget()` |

Every shape and `gfx.widgetRect()` take an anchor where they take a widget. An unknown field ends the run with a `TypeError` at the call (`gfx.rect: an anchor has no 'rows'`); a ref that the widget does not have draws nothing.

**Where.** The place is worked out when the canvas paints, from where the item is now, as `ui` finds it. The shape follows scrolling, column resizing, sorting, zooming, splitters and window moves without a new `present()`.

**Repainting.** The canvas watches the anchored widget and its viewport: their paints (a scroll, a new value, a layout change all repaint them), and moves, resizes, shows and hides of the widget and its parents. It then works the anchors out again, once, after the events, and repaints only when a place changed. Nothing is polled.

**`follow`.** In a table, tree or list, `{row: 4}` is whatever item is in row 4 when the canvas paints. `follow: "item"` keeps the shape on the item that was there the first time it was found: sorted elsewhere, the shape goes along; filtered out, the shape waits until it is back; removed, the shape is gone for good. It pins the item in the model under every proxy model, so a `QSortFilterProxyModel` between view and data is no obstacle.

```js
gfx.rect({widget: 'inventoryTable', row: 4, column: 1, follow: 'item'}, {stroke: 'red', width: 3});
```

**`clip`.** By default (`clip: true`) a shape on an item is cut where the item is cut: at the view's viewport, the scroll areas around it and the window. A cell half scrolled out shows half its frame. `clip: false` draws the whole shape, also over the header or the scroll bar. Arrows are never cut.

**When nothing is drawn.** The shape is left out, and comes back when the item does, while:

- the item is gone (a removed row, a deleted graphics item) or out of view (scrolled away, below a collapsed row, an action in the tool bar's overflow);
- the widget or one of its ancestors is hidden, or the widget is not in the target's window;
- scripts cannot see the widget: hidden with `ScriptUi::hideWidget()` or one of ScriptHost's own.

**Menus and popups.** A menu, a context menu or a combo box's open list is a window of its own, and a canvas draws only in the window of its target. A shape anchored to them is not drawn. To draw on a popup, the application attaches a canvas to that window.

**Ids.** `{widget: 17}` names the widget with that id from `ui`. The canvas reads the id the widget was given, so it works also where this engine has no `exposeWidgets()`: an id handed over by another program or another engine. A widget that never had an id cannot be named by one.

`examples/LibraryExample` ships `highlight-lowest-stock.js` (the tool bar's "Start 'Highlight the lowest stock'"): it finds the lowest quantity with `ui.items()` and frames that cell with an item anchor until the run is stopped.

### The frame loop

```js
let x = 0;
gfx.onFrame(dt => {                 // dt: milliseconds since the last frame
    x = (x + 0.2 * dt) % gfx.width;
    gfx.clear();
    gfx.circle(x, 50, 10, {fill: 'red', stroke: 'none'});
    gfx.present();
});
```

`fn(dt)` is called once per screen refresh (`QScreen::refreshRate`, 60 when unknown), from one timer of the canvas for every run, which runs only while some run has a frame handler. A handler slower than a refresh skips frames - none pile up - so movement goes by `dt`, not by counting frames. Frames run between events and timers like an event handler, and take turns with key and mouse events, so input still arrives.

A frame handler keeps the run alive until `gfx.offFrame()`; then, with no timer and no handler left, the run ends. An exception in the handler ends the run (phase `runtime`). Mind the time limit: with the engine's `Limits` a run ends after 5 minutes; a game the application starts sets `RunOptions::timeoutMs = 0` (see [Running until stopped](#running-until-stopped)).

### Helpers

For games, all in the script, without a round trip to the application:

| | |
|---|---|
| `pointInRect(px, py, x, y, w, h)`, `pointInCircle(px, py, cx, cy, r)` | Hit tests |
| `rectsOverlap(x1, y1, w1, h1, x2, y2, w2, h2)`, `circlesOverlap(x1, y1, r1, x2, y2, r2)` | Collisions |
| `measureText(text, font?)` | `{width, height, ascent, descent}` of one line |
| `ease.linear`, `inQuad`, `outQuad`, `inOutQuad`, `inCubic`, `outCubic`, `inOutCubic`, `outBack`, `outBounce` | 0..1 to 0..1 |
| `tween(from, to, ms, easing?)` | `{value, done, elapsed, step(dt), reset()}`; `easing` a name of `gfx.ease` or a function; `step(dt)` moves it on and returns the value |

```js
const fade = gfx.tween(1, 0, 500, 'outQuad');
gfx.onFrame(dt => {
    const opacity = fade.step(dt);
    ...
    if (fade.done) gfx.offFrame();
});
```

### Drawing functions of the application

The application can add drawing functions of its own, painted with `QPainter`, for what scripts would otherwise build from many shapes:

```cpp
canvas->addDrawFunction("star",
    [](QPainter& painter, const QVariantList& args) {          // at paint time
        painter.drawPath(starPath(args[0].toDouble(), args[1].toDouble(), args[2].toDouble()));
    },
    "/** A star around (x, y). */\nfunction star(x: number, y: number, r: number): void;",
    [](const QVariantList& args) {                             // where it paints
        const double r = args[2].toDouble();
        return QRectF(args[0].toDouble() - r, args[1].toDouble() - r, 2 * r, 2 * r);
    });
```

```js
gfx.style({fill: 'gold', stroke: '#a07000'});
gfx.draw.star(100, 60, 20);
```

- The arguments come as they were passed: numbers, strings, arrays as `QVariantList`, objects as `QVariantMap`.
- The painter has the call's transform, pen, brush and opacity set, from `gfx.style()`. What the function changes on the painter is undone after it.
- The bounds function says where a call paints, in its own coordinates, so only that is repainted. **Without it, every frame with such a call repaints the whole canvas.**
- The declaration appears in `apiDefinition()`, inside `namespace draw`; an empty one declares `function name(...args: any[]): void;`. `check()` knows the function at once (`methodsChanged` is emitted) and catches typos below `gfx.draw.` with a "did you mean".
- **A run has the functions there were when it started**: one added later reaches the next runs.
- `removeDrawFunction(name)` takes one back; `drawFunctions()` lists them.

### Requested runs and dry runs

A requested run gets no `gfx` - and no `"resize"` event - unless the application allows it:

```cpp
canvas->setAllowedForRequestedRuns(true);
```

Until then `check(code, true)` reports `the application does not let requested scripts use 'gfx'` and `gfx` is undefined in such a run. A dry run draws as any other run: drawing changes none of the application's data.

### Speed

- **Use the batch forms** (`rects`, `circles`, `lines`) for many shapes of one style: one call for all of them.
- **Use one style object or `gfx.style()`** for many shapes, not a new object per shape. A style object is read on every call; `gfx.style()` once.
- **Present once per frame.** Each `present()` hands a frame over; the canvas shows only the newest.
- **Reuse gradients**, and give drawing functions a bounds function.
- **Do not call `widgetRect` per frame**: it waits for the GUI thread.

What a frame of moving 4 x 4 rectangles costs. *Record*: the script drawing the frame, on its thread, `present()` included. *Paint*: the canvas painting the frame on the GUI thread (into an image, as Qt's raster backing store does). Recording and painting run side by side, on two threads.

| ms per frame | 2,000 shapes: record | paint | 5,000 shapes: record | paint |
|---|---|---|---|---|
| `rect(x, y, w, h, style)`, a style object per call | 1.6 | 0.2 | 6.7 | 0.7 |
| `rect(x, y, w, h)` after `gfx.style()` | 1.3 | 0.2 | 4.1 | 0.7 |
| `rects([...])`, the array built each frame | 0.4 | 0.4 | 1.4 | 0.7 |
| `draw.dot(x, y)`, a drawing function without bounds | 3.6 | 1.1 | 9.2 | 2.7 |

Release build (x64-Release, MSVC 2022, Qt 5.15.2), Windows 10, Intel Core i9-13900K. 2,000 moving shapes take under 2 ms a frame - far within the 16.7 ms of a 60 Hz screen. A Debug build is 10 to 20 times slower at recording (5,000 shapes: 54 / 43 / 18 / 74 ms) and about 5 times at painting.

The numbers come from the test `TST_ScriptCanvas::testBenchmark` (it prints them and asserts nothing): `installation/bin/ScriptHostTest.exe`.

### Known limits

- **One canvas per engine.** A second canvas attached to the same engine takes `gfx` over for new runs.
- **Text is one line**: no wrapping, no `maxWidth`. `measureText` tells a script how wide a line is.
- **Native child widgets**: the canvas is a sibling widget, and cannot paint over a native child (a `QOpenGLWidget` in native mode, an embedded native window). Over such a widget it stays empty.
- **Item anchors in other windows**: menus and popups need a canvas of their own (see [Item anchors](#item-anchors)).
- **The definition budget.** The declaration of `gfx` is longer than the default `setApiBudgetChars()` (6000), so `apiDefinition()` without a query shows `gfx` as one index line. A program that writes scripts (an assistant, a remote client) should ask for `apiDefinition("gfx")`, which comes whole, or the application raises the budget.

## Extensions: objects of your own

A method is called with JSON on the GUI thread, counted, recorded and checked against its definition: right for working on the application's data. An extension is an object every run gets under a global name, called directly on the script's thread: for what is called thousands of times a second, or keeps state per run - a drawing surface, a device, a game API. `gfx` is one.

```cpp
#include "ScriptHost.h"

// The object a run gets: lives on the run's thread.
class Counter : public QObject
{
    Q_OBJECT
public:
    explicit Counter(const ScriptHost::ScriptRunContext& context) : m_context(context) {}
    Q_INVOKABLE int next() { return ++m_n; }
    Q_INVOKABLE void reset(int to)
    {
        if (to < 0)
            m_context.throwError("counter.reset: the value must not be negative");
        else
            m_n = to;
    }
private:
    ScriptHost::ScriptRunContext m_context;
    int m_n = 0;
};

class CounterExtension : public ScriptHost::ScriptExtension
{
public:
    CounterExtension() : ScriptExtension("counter") {}
    QStringList members() const override { return {"next", "reset"}; }     // for check()
    QString declaration() const override                                   // for apiDefinition()
    {
        return "declare namespace counter {\n"
               "  /** The next number, from 1. */\n  function next(): number;\n"
               "  function reset(to: number): void;\n}\n";
    }
    QObject* createRunObject(const ScriptHost::ScriptRunContext& context) override
    {
        return new Counter(context);
    }
};

engine->addExtension(QSharedPointer<CounterExtension>::create());
```

```js
log(counter.next(), counter.next());     // 1 2
```

The script calls the object's `Q_INVOKABLE` functions and reads its properties. Unlike a method's, such a call is not counted toward `maxCalls`, not recorded in `calls`, not stopped at by the debugger, and not checked for being read-only.

### Threads and ownership

| | Runs on |
|---|---|
| `members()`, `declaration()` | The GUI thread, each time `check()` or `apiDefinition()` runs. They may change; emit `changed()` when they do, and the engine emits `methodsChanged()` |
| `createRunObject(context)`, `glue()` | The run's thread, when the run starts, before the body. Runs start side by side: both must be safe against each other and against the GUI thread |
| The per-run object | The run's thread. The run owns it and deletes it there when the script is over, while the run's JavaScript engine still exists. Return it without a parent |
| `runEnded(id)` | The GUI thread, once per run that had the extension, on every end, after the per-run object is gone and before `runFinished` |

The engine and every run that has the extension hold a reference to it: `removeExtension(name)` while runs go on is safe; they keep it, new runs go without it.

`glue()` may return a JavaScript function that takes the per-run object and returns what the script sees under the name - for defaults, overloads or plain JavaScript helpers:

```js
(function (native) { return { next: function () { return native.next(); }, twice: function () { return native.next() * 2; } }; })
```

### The run context

The `ScriptRunContext` passed to `createRunObject` is the way back into the run. Keep a copy in the per-run object; a copy stays safe after the run ended.

| `ScriptRunContext` | |
|---|---|
| `runId()`, `isRequested()`, `isDryRun()`, `isActive()` | Any thread. `isActive()` is false once the script is over |
| `throwError(message)` | The run's thread, in a call from the script: throws a JavaScript `Error` once the call returns |
| `log(text)` | The run's thread: a line in the run's log |
| `schedule(key, callback)` | Any thread: runs `callback` on the run's thread, once the body has returned, between timers and events like an event handler. False when the run is over |
| `call(fn, args)` | The run's thread, in a scheduled callback: calls a script function; an exception it throws ends the run as `runtime` |
| `setKeepAlive(key, keep)` | Any thread: while any key is held, the run goes on after its body, like a run with a timer |

**Coalescing.** With a key, at most one callback per key waits: a newer one replaces the waiting one. A tick from the application that the script cannot keep up with is then skipped, not queued - this is how `gfx.onFrame` skips frames. An empty key queues every callback. A callback still waiting when the run ends is dropped on the run's thread, before the per-run object is deleted, so it may hold a plain pointer to that object. Do not capture `QJSValue`s in a callback: keep them in the per-run object.

```cpp
// GUI side: a tick for every run that asked for ticks
for (const Ticked& run : m_runs)
    run.context.schedule("tick", [object = run.object]() { object->tick(); });

// the per-run object, on the run's thread
void Ticker::tick() { m_context.call(m_handler, {QJSValue(m_count++)}); }
```

**Keep-alive.** A script that registers a handler with an extension (`gfx.onFrame(fn)`) expects to go on after its body: the per-run object calls `setKeepAlive("handler", true)`, and `false` when the handler is removed. A pending scheduled callback keeps the run alive by itself until it ran.

### Switches, requested runs and dry runs

```cpp
engine->setExtensionEnabled("counter", false);              // durable, by name; default enabled
engine->allowExtensionForRequestedRuns("counter");          // requested runs get none by default
```

A disabled extension is not in new runs nor in `apiDefinition()`, and `check()` rejects a use of it. A requested run gets only the extensions allowed for it; `check(code, true)` checks as such a run. `extensions()` lists the names added.

`check()` validates every `name.member` against `members()` with a "did you mean"; nested members are given dotted (`"draw.star"`, `"ease.outQuad"`). `check()` and the syntax check never create a per-run object. A dry run does, with `context.isDryRun()` true: the per-run object must then leave the application's data alone - drawing on an overlay, or answering, is fine.

An extension's name is a global of its own: `addExtension()` refuses, with a warning, a name that is not an identifier or that a method has or starts with (`db` while `db.read` is registered). Keep extension names and the name spaces of methods apart. Adding a name again replaces the extension; runs already going keep the one they started with.

## Reading and changing the UI

With ScriptHostWidgets, scripts can read the application's widget tree, change it, and [build dialogs of their own](#building-dialogs-from-scripts). One call sets it up:

```cpp
#include "ScriptHostWidgets.h"

ScriptHost::ScriptUi* ui = ScriptHost::exposeWidgets(engine, mainWindow);   // a child of mainWindow
```

```js
const ok = ui.find({class: 'QPushButton', text: 'OK'})[0];
log(ui.info(ok.id).sizeHint.width);
ui.setProperty(ok.id, 'text', 'Apply');
setTimeout(() => ui.restore(), 3000);        // as it was, three seconds later
```

The 40 tools are ordinary [methods](#the-methods-a-script-can-call) named `ui.*`, in the group `UI`. They are checked against their definitions, count toward the call limits, appear in the Scripts window and in the definition, and each can be switched off on its own (see [Switching functions off](#switching-functions-off)). The reading tools are read-only; the others are not, which matters for [dry runs](#dry-run) and for [approval](#approval).

One `ScriptUi` serves one engine: calling `exposeWidgets()` again on the same engine moves the `ui` methods to the new root. Deleting the `ScriptUi` unregisters them. Like the engine, it is used on the GUI thread only.

### What scripts see

Scripts see the root and every widget below it, including child windows such as dialogs, and nothing else. They never see:

- ScriptHost's own widgets: the canvas, the script editor, the Scripts panel, the approval dialog, and classes derived from them.
- A widget the application hid, and everything below it:

```cpp
ScriptHost::ScriptUi::hideWidget(settingsPanel);          // or the dynamic property "scripthost_hidden" = true
ScriptHost::ScriptUi::hideWidget(settingsPanel, false);   // visible to scripts again
```

A widget that scripts cannot see is in no result, and a call that names it fails as if it did not exist. In `layout.items` (see `ui.info()` below) it is left out, and the other items keep their index. `hideWidget()` applies to every `ScriptUi`.

### Widgets and their ids

Every tool that takes a `widget` accepts an id (a number) or an objectName. A name means the first visible widget with that name, in tree order. A widget gets an id the first time a script sees it, and keeps it for as long as the widget lives, in every run and every `ScriptUi`. Ids are not reused.

Most tools return a node:

| Field | |
|---|---|
| `id` | The widget's id |
| `name` | Its objectName; may be empty |
| `class` | Its class, as its meta-object names it (`QPushButton`). A subclass without `Q_OBJECT` reports its base class |
| `rect` | `{x, y, width, height}`, in the root's coordinates |
| `visibleRect`, `clipped` | The part of `rect` that is shown, or null; `clipped` when that is not all of it. See [What is really visible](#what-is-really-visible) |
| `window` | Only for a widget in another window than the root's: that window's id |
| `visible`, `enabled` | |
| `focus` | It is the focus widget of its window |
| `text` | Only when the widget has one and scripts may read it (see [Privacy](#privacy-passwords-and-text)): its `text`, `title`, `plainText` or `currentText` property, or a window's title |

Children come in the order of `QObject::children()`. That is the stacking order, which is not always the order on screen: a `QSplitter` in particular may list its panes in another order. `ui.info()` gives a layout's items in their order.

### Reading

| Tool | Returns |
|---|---|
| `ui.root()` | The root's node |
| `ui.tree(widget?, depth?)` | The node with its `children`, nested `depth` levels deep (default: all levels). The whole window in one call |
| `ui.children(widget)` | The child nodes, without their own children |
| `ui.parent(widget)` | The parent's node; null for the root |
| `ui.find({name?, class?, text?, exact?})` | The nodes that match every criterion given, in tree order. `name` and `text` match as a substring, ignoring case, or exactly with `exact: true`. `class` matches by inheritance: `"QAbstractButton"` also finds push buttons |
| `ui.at(x, y)` | The node of the shown widget under the point (root coordinates); null outside the root |
| `ui.items(widget, range?)` | The items of a view, tab bar, menu, tool bar or graphics view, or the parts of a slider, spin box, scroll bar, ...: each with its `ref` and rectangles. See [Positions inside widgets](#positions-inside-widgets) |
| `ui.itemAt(x, y)` | The widget with items under the point, and its item there |
| `ui.textGeometry(widget, {from?, to?}?)` | Where the text, the cursor and the selection of a text field or label are |
| `ui.popups()` | The open menus, combo lists, popups and tool tip of the root |
| `ui.map(widget?, pointOrRect, from, to)` | A point or rectangle from one coordinate space to another: `widget`, `root`, `window`, `frame`, `screen` |
| `ui.window(widget?)` | The widget's top-level window: title, geometry, state and screen |
| `ui.info(widget)` | The node plus `geometry` (in the parent's coordinates), `sizeHint`, `minimumSizeHint`, `minimumSize`, `maximumSize`, `sizePolicy` and `toolTip`. Also the layout the widget sits in (`parentLayout`) and its own layout (`layout`): type, spacing, margins and items, each with its index and stretch, its row, column and spans, or its form row and role. Also `covered` and `coveredBy` (other windows over it) and, for a scroll area, `scroll` |
| `ui.property(widget, name)` | A readable `Q_PROPERTY`, as JSON |
| `ui.focused()` | The node of the focus widget, or null |
| `ui.tabOrder(widget?)` | The nodes of the widget's window (default: the root's window) that take the focus by Tab, in tab order |

Property values as JSON:

| Type | JSON |
|---|---|
| Numbers, strings, booleans | As they are |
| Enums | The key name: `"Horizontal"` |
| Flags | Joined by `\|`: `"AlignLeft\|AlignTop"` |
| Size, point, rect | `{width, height}`, `{x, y}`, `{x, y, width, height}` |
| Colour | `"#rrggbb"`, or `"#aarrggbb"` when it is not opaque |
| Font | `{family, pointSize, pixelSize, bold, italic}` |
| Size policy | `{horizontal, vertical, horizontalStretch, verticalStretch}` |
| Other types | null |

### Changing

Each tool returns the widget's node, unless the table says otherwise. The node also has `managedByLayout: true` when a layout places the widget: the layout may move or resize the widget again at its next pass.

| Tool | |
|---|---|
| `ui.move(widget, x, y)`, `ui.resize(widget, width, height)`, `ui.setGeometry(widget, x, y, width, height)` | In the parent's coordinates |
| `ui.show(widget)`, `ui.hide(widget)` | A window opens or closes |
| `ui.setEnabled(widget, enabled)` | |
| `ui.raise(widget)`, `ui.lower(widget)` | Among its siblings |
| `ui.setFocus(widget)` | |
| `ui.setTabOrder([widget, ...])` | Tab goes from each widget to the next; all must be in one window. Returns the new tab order |
| `ui.setCurrentIndex(widget, index)` | Of a `QTabWidget`, `QStackedWidget`, `QComboBox`, `QTabBar` or `QToolBox` |
| `ui.setLayout(widget, {spacing?, margins?, alignment?, direction?})` | The widget's own layout. `margins` is a number or `{left?, top?, right?, bottom?}`, `alignment` is like `"AlignLeft\|AlignTop"`, and `direction` (box layouts only) is `"LeftToRight"` ... `"BottomToTop"`. Returns the layout as `ui.info()` describes it |
| `ui.setStretch(widget, stretch, at?)` | The widget's stretch in its box layout. With `at` as `{row}` or `{column}`, the stretch of that row or column in the widget's own grid layout instead; then it returns the layout |
| `ui.setSplitterSizes(widget, [sizes])` | One size per pane of a `QSplitter`. Returns the sizes the splitter took |
| `ui.moveToLayout(widget, target, at?)` | Into the layout of `target`, reparented: at `{index}` in a box layout (default: the end), at `{row, column, rowSpan?, columnSpan?}` in a grid, or at `{index}` as a new row of a form |
| `ui.reorder(widget, index)` | To another place in its box layout, with its stretch |
| `ui.setProperty(widget, name, value)` | A writable `Q_PROPERTY`, from JSON as in the table above. It also takes sizes as `"100x20"`, points as `"10, 20"`, rects as `"10, 20, 100, 30"`, colours as a name or `{r, g, b, a?}`, and a font as only the parts that change |
| `ui.restore()` | Undoes what this run changed with these tools, the latest change first, and skips widgets that are gone. Returns `{restored, skipped}` |

### Undo

Every changing tool, `ui.create()` and `ui.close()` included, records how to undo itself in the journal of the calling run. `ui.restore()` works through that journal: the latest change first, then the one before it. So the order of the script's changes matters: restoring the sizes of a splitter that has since been turned on its side would not fit, which is why the [rearranging example](#examples) sets the sizes before it turns the splitter.

Changes stay after the run ends unless the run calls `ui.restore()`. The journal lives only as long as the run: a script that wants its changes undone later keeps itself alive, with a timer or an event handler, and calls `ui.restore()` then:

```js
ui.hide('statusBar');
setTimeout(() => ui.restore(), 5000);       // the timer keeps the run alive until then
```

### Dry runs

In a [dry run](#dry-run) the reading tools run; the changing tools change nothing and answer with their example (a sample node, for most of them). The ids in these examples are `-1`, which no widget has, so a reading tool given one fails with `no widget with the id -1` and never reaches a widget of the application by chance.

### Requested runs and the UI

Requested runs may call the `ui` methods like any other methods, under the [approval](#approval) rules set. A script that calls a changing tool is a changing script, so `Approval::ChangingScripts` asks the user before it runs. Reading the UI also tells a lot: how the application is built, and what its widgets show. If that matters, switch the group `UI` or single tools off for everyone, or hide widgets. Widget signals reach a requested run only with `allowEventForRequestedRuns("ui")` (see [Signals as events](#signals-as-events)).

### Privacy: passwords and text

The text of a `QLineEdit` whose echo mode is not `Normal` (a password field) is never returned. Its node has no `text`, `ui.find()` does not match it by text, and `ui.property()` refuses its `text`, `displayText` and `selectedText`. String arguments of its signals arrive as null.

An application whose widgets show data that scripts must not read switches all text off:

```cpp
ScriptHost::exposeWidgets(engine, mainWindow)->setTextReadable(false);
```

Then no node has a `text` or a tool tip, `ui.find()` refuses `text`, `ui.property()` refuses every string property except `objectName`, and string arguments of signals arrive as null.

## Building dialogs from scripts

`ui.create()` builds a widget, or a whole dialog, in one call. `ui.exec()` opens a dialog and waits for the answer:

```js
const d = ui.create({class: 'QDialog', title: 'Look up an item', layout: {type: 'vbox', items: [
    {class: 'QLabel', text: 'Which item?'},
    {class: 'QLineEdit', name: 'name', placeholderText: 'Screws'},
    {class: 'QDialogButtonBox', standardButtons: 'Ok|Cancel'}]}});
const answer = ui.exec(d.id);               // {accepted: true, button: "OK"}
if (answer.accepted)
    log(ui.property(d.ids.name, 'text'));
```

`ui.create(spec, {parent?, at?}?)` returns `{id, ids}`: the id of the top widget, and the ids of all named widgets by name. Use `d.ids.name` rather than the plain name `'name'`, because a widget of the application with the same objectName could come first in tree order.

### The spec

| Key | |
|---|---|
| `class` | Required. One of the [allowed classes](#allowed-classes) |
| `name` | The objectName. The widget's id goes into `ids` under this name |
| `title` | The `title` property where the class has one (`QGroupBox`), otherwise the window title (a dialog, a tab page) |
| any property | A writable `Q_PROPERTY`, converted as `ui.setProperty()` converts it: `text`, `checked`, `placeholderText`, `standardButtons: "Ok\|Cancel"`, `orientation: "Horizontal"`, and so on. `minimum` and `maximum` are set before the other properties, so `value` is not clamped by the default range |
| `layout` | `{type, spacing?, margins?, items}`. `type` is `"vbox"`, `"hbox"`, `"grid"` or `"form"`. `items` are specs, each with its place in the layout (below) |
| `children` | Specs for the pages of a `QTabWidget` (each tab is named by its page's `title`), the panes of a `QSplitter`, or the one widget of a `QScrollArea` |
| `items` | Strings: the entries of a `QComboBox` or `QListWidget` |
| `role` | `"accept"` or `"reject"`: a button that closes its dialog that way. Only inside a dialog |

The place of a layout item:

| Layout | Keys on the item |
|---|---|
| `vbox`, `hbox` | `stretch`. An item with only `{stretch: n}` is an empty stretch |
| `grid` | `row` (default: the item's index), `column` (default 0), `rowSpan`, `columnSpan` |
| `form` | `label`: the text of the row's label. Without it, the widget takes the whole row |

A layout cannot contain another layout directly. Wrap the inner one in a widget: `{class: 'QWidget', layout: {...}}`.

Everything is checked before anything is attached. A class that is not allowed, a property that does not exist, a value that does not fit, `items` on a class that takes none: the call fails with the reason, and nothing of the spec is left behind.

Where the result goes:

| Options | |
|---|---|
| none | A window of its own, over the root and closed until `ui.show()` or `ui.exec()` opens it |
| `{parent}` | Into the parent's layout, at the end; a grid needs `at`. When the parent has no layout, onto the parent, shown |
| `{parent, at}` | Into the parent's layout at `at`, as in `ui.moveToLayout()`: `{index}` in a box layout or a form, `{row, column, rowSpan?, columnSpan?}` in a grid |

`parent` can be any widget scripts can see, including the application's own, so a script can add a button to an existing toolbar or form.

### Buttons that close the dialog

A `QDialogButtonBox` inside a dialog closes it by itself: its accepting buttons (OK, Yes, Save) accept the dialog, and its rejecting buttons (Cancel, No, Close) reject it. A single button does the same with `role`:

```js
{class: 'QPushButton', text: 'Delete', role: 'accept'}
```

### Allowed classes

`ui.create()` makes only the classes on the allowed list. The list starts with:

| Kind | Classes |
|---|---|
| Containers | `QWidget`, `QDialog`, `QFrame`, `QGroupBox`, `QTabWidget`, `QScrollArea`, `QSplitter` |
| Controls | `QLabel`, `QPushButton`, `QToolButton`, `QCheckBox`, `QRadioButton`, `QLineEdit`, `QTextEdit`, `QPlainTextEdit`, `QSpinBox`, `QDoubleSpinBox`, `QSlider`, `QComboBox`, `QListWidget`, `QProgressBar`, `QDialogButtonBox` |

The application changes the list on the `ScriptUi`:

```cpp
ScriptHost::ScriptUi* ui = ScriptHost::exposeWidgets(engine, mainWindow);
ui->addWidgetFactory("ColorPicker", [] { return new ColorPicker; });   // a class of its own
ui->removeWidgetClass("QTextEdit");                                      // no rich text from scripts
QStringList allowed = ui->widgetClasses();                               // the list as it is now
```

A factory returns a new widget without a parent. Adding a name again replaces its factory. Any other class fails: `the class 'QWebEngineView' is not allowed`.

### Modal and non-modal

`ui.exec(dialog)` opens a `QDialog`, modal for its window, and waits until it closes. The script waits; the application does not. It returns `{accepted, button?}`, where `button` is the button clicked last: its objectName, or its text without `&` when it has no objectName. It opens any dialog that scripts can see, not only one the script created.

**The time limit still applies.** While `ui.exec()` waits for the user, the run's time goes on: with the engine's `Limits` that is 5 minutes, and then the run ends and its dialog goes with it. An application that runs such scripts itself lifts the limit (`RunOptions::timeoutMs = 0`, see [Running until stopped](#running-until-stopped)); a requested run always has the engine's limits.

`ui.show(dialog)` opens it without waiting: the script goes on, and so does the user. The dialog stays open only while the run lives, so the script keeps the run alive with `on()` handlers, and ends it by removing them:

```js
const d = ui.create({class: 'QDialog', title: 'Counter', layout: {type: 'hbox', items: [
    {class: 'QPushButton', name: 'add', text: 'Add one'},
    {class: 'QLabel', name: 'count', text: '0'}]}});
let n = 0;
const clicked = ui.connect(d.ids.add, 'clicked');
const closed = ui.connect(d.id, 'finished');
on(clicked, () => ui.setProperty(d.ids.count, 'text', String(++n)));
on(closed, () => { off(clicked); off(closed); });    // no handler left: the run ends
ui.show(d.id);
return 'counting';
```

### Signals as events

`ui.connect(widget, signal)` forwards a widget's signal to the calling run as an [event](#events-keys-mouse-and-your-own), and returns the event's name, `"ui:<id>:<signal>"`. So connecting and handling fit on one line:

```js
on(ui.connect(okButton, 'clicked'), event => log('clicked, checked:', event.checked));
```

The widget can be one the script created or one of the application's. `signal` is a name, which picks the overload with the most arguments (`"clicked"` is `clicked(bool)`), or a signature: `"currentIndexChanged(int)"`. Connecting the same signal twice reuses the first connection. `ui.disconnect(widget, signal)` stops it and returns whether it was connected. Both are read-only: they change nothing in the application.

The event's data:

| Field | |
|---|---|
| `widget` | The id of the widget that sent the signal |
| `signal` | The signal's name |
| `args` | The signal's arguments, in order, as JSON |
| one field per argument | Named as in Qt's declaration (`checked`, `index`). Where Qt has no name, the field is named by type: `checked` (bool), `text` (string), `value` (int or double), otherwise `arg<n>` |

A widget argument arrives as its id. A string argument of a password field, or of any widget while `setTextReadable(false)` is set, arrives as null. Any signal whose arguments Qt can convert works, not only the common ones.

Like every event, a signal reaches the script only after its body has returned (see [When events arrive](#when-events-arrive)), and its handler keeps the run alive.

**Requested runs** get no widget signals unless the application allows the event family `"ui"`: without it, `ui.connect()` throws `the application does not let requested scripts receive widget signals`.

```cpp
engine->allowEventForRequestedRuns("ui");    // covers every "ui:..." event
```

### Lifetime

- Everything a run created goes when the run ends: when it finishes, fails, reaches a limit or is stopped. The widgets are hidden at once and deleted. A script keeps its dialog by staying alive.
- A run's signal connections end with it.
- `ui.restore()` also removes what the run created, since `ui.create()` is in the journal (see [Undo](#undo)).
- `ui.close(widget)` closes a widget; a dialog is rejected. It refuses the root (`the root cannot be closed`), so that a script cannot close the application's main window. It is recorded for `ui.restore()`. It returns the node, or null when closing deleted the widget (`Qt::WA_DeleteOnClose`).
- `ui.destroy(widget)` deletes a widget at once, but only one this run created, or one below it: `only a widget this run created can be destroyed`. The application's own widgets can be hidden or closed, never deleted, so that it is not left with dangling pointers.
- Deleting the `ScriptUi` deletes everything scripts created.

In a dry run `ui.create()` makes nothing and answers with its example, `{id: -1, ids: {ok: -1}}`, and `ui.exec()` answers `{accepted: true, button: "OK"}`. A script that goes on to read its own widgets fails there: `ui.property(d.id, 'text')` with `no widget with the id -1`, and `ui.property(d.ids.name, 'text')` with `'widget' is missing`, as the example has no `name`. A dry run of `look-up-item.js` ends that way, after `ui.create()` and `ui.exec()`, without touching the application.

### Examples

`examples/LibraryExample` calls `exposeWidgets()` on its main window and ships three scripts for it:

| Script | Shows |
|---|---|
| `print-widget-tree.js` | `ui.tree()`, walked in the script: one line per widget, indented by depth |
| `rearrange-window.js` | `ui.setSplitterSizes()` and `ui.setProperty()` turn the panes side by side, and `ui.restore()` from a timer puts them back after three seconds |
| `look-up-item.js` | A dialog with a line edit and OK/Cancel from one `ui.create()`, `ui.exec()`, and the answer used for `inventory.get()` |

The example hides its Scripts window frame with `hideWidget()`; the panel inside it is hidden anyway as ScriptHost's own.

## Positions inside widgets

A node gives a widget's rectangle. Scripts that point at, check or draw on what lies inside a widget - a table cell, a tab, a menu entry, a slider's handle, a word in a text field, an item of a graphics scene - use the tools of this section. They are read-only `ui` tools like the others: checked, counted, and each one can be switched off on its own (`engine->setMethodEnabled("ui.items", false)`). The canvas finds the same places for its [item anchors](#item-anchors), so a highlight lands where `ui` said the item is.

```js
// The cell of the lowest quantity, in column 1 of every row.
const cells = ui.items('inventoryTable', {all: true, columns: [1, 1]}).items;
const lowest = cells.reduce((a, b) => Number(b.text) < Number(a.text) ? b : a);
log(JSON.stringify(lowest.ref) + ' at ' + JSON.stringify(lowest.visibleRect));   // {"row":4,"column":1} at {...}
```

### Items and their refs

`ui.items(widget, range?)` lists the parts of a widget: `{kind, items: [...], truncated?}`, plus fields of its kind. Every item has a `ref`, its `rect` and its `visibleRect`, both in root coordinates and null when the item is not laid out or not seen. The `ref` names the item: a script keeps it, finds the item again in a later answer, and hands it to the canvas. A widget without items is refused (`a QPushButton has no items`).

| Widget | `kind` | `ref` | The item's other fields |
|---|---|---|---|
| `QTableView`, `QTableWidget` | `table` | `{row, column}` | `text`, `selected`, `current`, `enabled`, `checked` (true, false or `"partial"`; only when it can be checked) |
| `QTreeView`, `QTreeWidget` | `tree` | `{path: [row, row below, ...], column}` | as a table, and `hasChildren`, `expanded` |
| `QListView`, `QListWidget` | `list` | `{row}` | as a table |
| Another `QAbstractItemView` | `view` | `{row, column}` | as a table |
| `QHeaderView` | `header` | `{section}` | `text` |
| `QTabBar`, `QTabWidget` | `tabs` | `{index}` | `text`, `current`, `enabled`, `tooltip` |
| `QToolBox` (its page buttons) | `toolbox` | `{index}` | as tabs |
| `QMenuBar`, `QMenu` | `menu` | `{index}` | `text`, `shortcut`, `enabled`, `visible`, `checkable`, `checked`, `separator`, `submenu` |
| `QToolBar` | `toolbar` | `{index}`; the extension button `{part: "extension"}` | as a menu, and `widget` (the id of the action's button) and `inOverflow` (it does not fit and sits in the extension's menu) |
| `QSlider` | `parts` | `{part}`: `"groove"`, `"handle"` | |
| `QScrollBar` | `parts` | `"addLine"`, `"subLine"`, `"addPage"`, `"subPage"`, `"slider"` | |
| `QSpinBox`, `QDoubleSpinBox` | `parts` | `"up"`, `"down"`, `"edit"` | |
| `QComboBox` | `parts` | `"arrow"`, `"edit"` | |
| `QGroupBox` | `parts` | `"checkbox"`, `"label"` | |
| `QDockWidget` | `parts` | `"title"`, `"close"`, `"float"` | |
| Another scroll area (`QTextEdit`, `QScrollArea`, ...) | `parts` | its shown scroll bars: `"vertical.slider"`, `"horizontal.addPage"`, ... | |
| `QGraphicsView` | `graphics` | `{index}`: the item's id | see [Graphics View](#graphics-view) |

`{index}` is a position - the third tab, the fifth action - except in a `QGraphicsView`, where it is an id that stays with the item. A tab moved to another place has another index; a graphics item keeps its id.

An item view's answer also has `visibleRows` and `visibleColumns` (`[first, last]` in view, or null), `scroll` (`{x, y, maxX, maxY}`: the scroll bars' values, in pixels or in items by the view's scroll mode), and for a table or a tree `headers`: its shown headers, `[{widget, orientation, items}]`, each as `ui.items(header)` lists it.

**Which items.** Without a range, an item view lists the items in view; a tree the rows shown, below expanded rows only. The range picks model rows and columns instead:

- `{rows: [first, last]}`, `{columns: [first, last]}`: those rows or columns. In a tree, `rows` counts the top-level rows and takes their expanded part along; for a header, the range runs along it.
- `{all: true}`: every row or column not given as a range; in a tree also below collapsed rows, which come with `rect: null`.

An answer holds at most 5000 items. Beyond that it ends with `truncated: true`: the script asks for the next range.

### The item at a point

`ui.itemAt(x, y)` (root coordinates) returns `{widget: node, item?}`: from the widget under the point up, the nearest widget with items, and its item there as `ui.items()` lists it. Where there is no item - an empty part of a view, a plain button - it returns the node `ui.at(x, y)` gives, with no `item`. Outside the root it returns null. On a slider, the handle wins over the groove: of the parts at the point, the smallest.

### Text

`ui.textGeometry(widget, {from?, to?}?)` tells where the text of a `QLineEdit`, `QTextEdit`, `QPlainTextEdit` or `QLabel` (plain text) is:

```js
const g = ui.textGeometry('customerName', {from: 0, to: 5});
// {length, cursor: {index, rect}, selection: {from, to, rects, text}, range: {from, to, rects, text}}
```

Positions are character indexes; in a `QTextEdit` each paragraph ends with one. `rects` has one rectangle per line, in root coordinates, not cut to what is seen. `range` is there when `from` or `to` is given (default 0 and the end); an empty range gives the caret at that place, 1 pixel wide. A label has no `cursor`. A password field gives the rectangles but no `text`, and with `setTextReadable(false)` no field has text.

### Popups

`ui.popups()` lists the open popups that belong to the root. Each is a window of its own:

| `kind` | |
|---|---|
| `combo` | A combo box's open list: `{widget, combo, view}`. Its entries: `ui.items(view)` |
| `menu` | An open menu or context menu: `{widget, opener?}`. Its actions: `ui.items(widget.id)` |
| `popup` | Another popup window of the root: `{widget}` |
| `tooltip` | The tool tip shown: `{rect, text?}` |

A menu belongs to the root when its parent chain leads into the root, or when it was opened from a menu bar or menu of the root. The visibility rules apply to popups as to every widget.

### Coordinates and windows

Rectangles are in root coordinates unless a tool says otherwise. `ui.map(widget?, pointOrRect, from, to)` converts a point `{x, y}` or a rectangle `{x, y, width, height}` and returns the same shape:

| Space | |
|---|---|
| `widget` | The widget given (needs one) |
| `root` | The root widget |
| `window` | The widget's top-level window - the root's when no widget is given - without its frame |
| `frame` | That window with its frame |
| `screen` | The desktop, in logical pixels |

```js
const onScreen = ui.map(null, {x: 10, y: 20}, 'root', 'screen');
const inButton = ui.map('okButton', onScreen, 'screen', 'widget');
```

`ui.window(widget?)` describes the top-level window of a widget (default: the root's): `{id, title, geometry, frameGeometry, active, minimized, maximized, fullScreen, modal, screen: {name, geometry, availableGeometry, devicePixelRatio, logicalDpi}}`, with the geometries in screen coordinates. `id` is null for a window scripts do not see. A node of a widget in another window than the root's - a dialog, a popup - carries `window`: that window's id. Its `rect` is still in root coordinates, through the screen.

### What is really visible

Every node has `visibleRect` and `clipped`. `visibleRect` is the part of `rect` that the widget's ancestors leave, up to its window: scroll areas, item viewports, splitters, the window's edge. It is null when nothing of the widget is shown, also on a tab page that is not the current one. `clipped` is true when `visibleRect` is not the whole widget. Items have a `visibleRect` of their own, by the same rule.

Other windows are not part of that. `ui.info(widget)` adds `covered`: whether another window of the application lies over the widget's `visibleRect`; when it does, `coveredBy` lists the ids of those windows that scripts see. On Windows the stacking order comes from the window system. On other platforms it is a guess: the active window, popups, stay-on-top and owned windows count as on top. For a scroll area, `ui.info` also gives `scroll` (`{x, y, maxX, maxY}`).

### Graphics View

`ui.items(view)` on a `QGraphicsView` lists the scene's items in view, topmost first, or with `{all: true}` every item of the scene, each `{ref: {index}, type, className?, sceneRect, rect, visibleRect, z, visible, enabled, selected, tooltip?, data0?}`, plus the view's `scroll`. `type` is the item's kind (`"rect"`, `"text"`, `"pixmap"`, ... or `"user<n>"`), `className` the class of a `QGraphicsObject`, `sceneRect` its bounds in scene coordinates, `data0` its `data(0)`. `ui.itemAt` finds the topmost item at a point.

The id in `{index}` is given to an item the first time a tool lists it, and stays its own while it lives. Ids are never given twice, so the ref of a deleted item names nothing rather than a new item at the same place.

### Limits

- **Graphics item ids** are kept in the item: `QGraphicsItem::setData(0x53480001, id)`, and the scene's last id in its dynamic property `scripthost_lastItemId`. An application must not use that data key for its own data.
- **The tool tip** does not tell which widget it belongs to. `ui.popups()` counts it as the root's when it lies on the root or within 16 pixels of it.
- **Label text positions** are approximate: a label's text is laid out as `QPainter::drawText` would, without its `indent()` and the indent of a framed label, so the rectangles can be a few pixels off there.
- **Popups are not hit**: `ui.at` and `ui.itemAt` look at the root's window only. To find an entry of an open menu or combo list, list it with `ui.popups()` and `ui.items()`.
- **Coverage** knows only the application's own windows. Another program's window over the application is not seen, and outside Windows the stacking order is a guess.
- **A list view** finds its rows in view by going over all rows: fast for thousands of rows, slower for hundreds of thousands.
- **Text in a big document**: a block of a `QTextEdit` that is not laid out yet gives no rectangles.

## Anchors for the application

What the canvas uses to place a shape on an item is public, for whatever else an application lays over its widgets: a speech bubble, a highlight, an overlay of its own.

```cpp
#include "ScriptHostWidgets.h"

ScriptHost::Anchor cell(table, QJsonObject{{"row", 4}, {"column", 1}});
cell.follow = ScriptHost::Anchor::Follow::Item;     // stay on the item when the table is sorted

auto* watcher = new ScriptHost::AnchorWatcher(window, overlay);
watcher->watch(cell);
connect(watcher, &ScriptHost::AnchorWatcher::changed, overlay, [=]() {
    const ScriptHost::AnchorPlace place = cell.place(window);   // in window coordinates
    overlay->showFrame(place.isShown() ? place.rect : QRect(), place.clip);
});
```

**`Anchor`** holds a widget, a ref as the [item anchor table](#item-anchors) lists it (without `widget`), `clip` and `follow`. `setFromJson()` reads the JSON form, `toJson()` writes it; the widget is the caller's to find. **`place(root)`** says where the anchor is now in `root`'s coordinates:

| `state` | |
|---|---|
| `Shown` | `rect` is the item, not cut; `clip` is what the views around it leave: a scroll area's viewport for its items, the widget for its parts, `at` and `rect` |
| `Hidden` | Not to be seen now: scrolled away, below a collapsed row, filtered out, the widget or an ancestor hidden, no such item (yet), not inside `root` |
| `Gone` | For good: the widget was deleted, or the item a `follow: "item"` anchor pinned was removed |

**`AnchorWatcher`** tells when to call `place()` again, without polling: `changed(widget)` at once when a watched widget or one of its ancestors up to the root moves, is resized, shown or hidden; `changed(nullptr)` after the event loop, once for all of them, when an item anchor's widget or viewport painted (a scroll, a sort, a new value, typing) or a watched widget was deleted. `place()` is cheap; calling it on every `changed` is the intended use.

**The application's own items.** `ItemGeometry::registerProvider()` adds a provider for widgets ScriptHost does not know - a code editor of its own, a custom viewer, a chart:

```cpp
static bool isEditor(const QWidget* w) { return qobject_cast<const MyEditor*>(w) != nullptr; }
static std::optional<QRect> lineRect(QWidget* w, const QJsonObject& ref)
{
    if (!ref.value("line").isDouble())
        return std::nullopt;
    return static_cast<MyEditor*>(w)->lineRect(ref.value("line").toInt());   // in the editor's coordinates
}

ScriptHost::ItemGeometry::Provider lines{"editor", isEditor, nullptr, lineRect, nullptr};
lines.refKeys = {"line"};
ScriptHost::ItemGeometry::registerProvider(lines);   // at start-up, before scripts run
```

From then on `{widget: 'editor', line: 12}` works in gfx, and `Anchor(editor, {{"line", 12}})` everywhere. `accepts` and `resolve` are required; `list` and `hit` are optional - without them `ui.items()` refuses the widget and `ui.itemAt()` gives no item on it. A registered provider comes before the built-in ones, so it can also take over a widget they know. `refKeys` names the keys `resolve` reads, so that gfx accepts them in an anchor; anchors of a scroll area other than `part`, `at` and `rect` are placed in its viewport. Its widget's paints are watched like any item anchor's: an editor that repaints when it scrolls needs nothing more.

## Requested runs

`requestRun()` is for runs that somebody other than the user asks for: a plugin, a remote connection, an assistant.

```cpp
engine->setRequesterName("the remote client");

ScriptHost::ScriptEngine::Request request;
request.code = code;            // or request.name = "Archive outdated objects", a saved script
request.args = QJsonObject{{"before", 2015}};
engine->requestRun(request,
    [](const QJsonObject& result) { sendBack(result); },
    [connection]() { return connection->isClosed(); });   // optional: is anybody still waiting?
```

What happens, in order:

1. Requested runs switched off (`setEnabled(false)`): `{"status":"error","phase":"unavailable","message":"running scripts is switched off"}`.
2. A name and no code: the script is looked up in the library, ignoring case. `there is no saved script '...'` (phase `check`) when there is none; `there is no script to run` when neither code nor name is given.
3. `Limits::maxConcurrentRuns` scripts running already: `the limit of 8 scripts running at once is reached; wait for one to finish` (phase `unavailable`). Requests are not queued.
4. The script is checked (syntax, methods). A mistake comes back at once; the user is not bothered.
5. Approval, where the kind of script needs it (below). Declined: `{"status":"error","phase":"declined","message":"the user declined the script","reason":"..."}`. No approval handler set: phase `approval`.
6. If an `abandoned` function was given, it is asked now. True: nobody waits for the result any more, and the run is dropped without one.
7. The script runs, with the engine's `Limits` - a request cannot choose others - and gets only the events the application allows (see [Requested runs get no events](#requested-runs-get-no-events)). `done` always gets a result, except for an abandoned request.

The run is recorded with `external` set: `isExternalRun(id)` is true while it runs, `runStarted` has `external == true`, and the `RunRecord` in `runs()` has `external` set.

### The requester name

`setRequesterName(name)` says who asks, in the words the user reads: "Allow the remote client to run scripts", "Requested by the remote client: run this script?", "Started: ... by the remote client" in the Runs list. Write it as it reads in the middle of a sentence, with its article. Default: "another program".

### Approval

Whether the user sees a requested script, and agrees, before it runs, is decided per kind of script. Every requested run is of exactly one kind:

| `ScriptKind` | A run is of this kind when |
|---|---|
| `NewReading` | the code came with the request and only calls read-only methods |
| `NewChanging` | the code came with the request and calls a method that is not read-only, or picks methods by computed names |
| `SavedReading`, `SavedChanging` | the same two, for a script of the library run by name that the user saved or the application ships (origin `user` or `application`). A script the requester saved itself counts as new |
| `DryRun` | it is a dry run, of whatever script: nothing is changed |

`setApprovalRequired(kind, bool)` switches one kind; by default none needs approval. `setApproval(...)` sets all of them at once:

| `setApproval(...)` | Needs approval |
|---|---|
| `Approval::Never` | no kind |
| `Approval::ChangingScripts` | `NewChanging` and `SavedChanging` |
| `Approval::Always` | every kind |

A script that runs unasked as a reading one is held to that while changing scripts of the same origin need approval: its first call to a changing method stops it (phase `approval`).

The user decides the same in the Scripts window, with one check box per kind under "Ask before running". `setApprovalUserConfigurable(kind, false)` takes one kind out of the user's hands, `setApprovalUserConfigurable(false)` all of them.

A run that needs approval is decided by the engine's approval handler. There is none by default - the engine has no window of its own - and without one such a request fails at once:

```json
{"status":"error","phase":"approval","message":"the script needs the user's approval, and the application set no approval handler to ask for it"}
```

With ScriptHostWidgets, one call installs a dialog:

```cpp
#include "ScriptHostWidgets.h"

ScriptHost::useApprovalDialog(engine, mainWindow);   // the window it opens over; may be deleted first
```

The dialog shows who asks, the code, the arguments and the methods the script uses, marked as reading or changing. The user can run it, test-run it (a dry run, with the result shown in the dialog) or decline with a reason that goes back to the requester. "Do not ask again for this script in this session" remembers the exact code. `useApprovalDialog` sets the engine's approval handler, so it replaces one set before. The dialog opens with `open()`, not `exec()`: `requestRun()` returns at once, no nested event loop runs (safe to call from a socket's `readyRead`), and the answer goes to the requester when the user closes the dialog. It closes without an answer when the engine is deleted.

`setApprovalHandler(handler)` sets the application's own handler instead; `nullptr` removes it. `approvalHandler()` returns the installed one, for example to wrap it. The handler gets an `ApprovalRequest` and may call `decide` later, from a window of its own:

| `ApprovalRequest` | |
|---|---|
| `kind` | The `ScriptKind` of the run |
| `name`, `code`, `args` | The saved script's name (empty for code that came with the request), the code, the arguments |
| `dryRun` | It is a dry run |
| `methods`, `changingMethods` | The methods the script uses, and those of them that are not read-only |
| `dynamic` | The script may call more than its source shows |

| `ApprovalDecision` | |
|---|---|
| `approved` | Run it |
| `reason` | Told to the requester when declined |
| `rememberForSession` | Do not ask again for this exact code |

Approval applies to `requestRun()` only. `run()` never asks.

## Saved scripts

```cpp
auto* library = new ScriptHost::ScriptLibrary(this);
library->setDirectory(appData + "/scripts");          // writable: the user's scripts
library->addReadOnlyDirectory(":/scripts");           // shipped with the application
engine->setLibrary(library);
```

One `.js` file per script, with a header of comment lines:

```js
// @name Archive outdated objects
// @description Sets the status of every object older than `before` to archived.
// @param before number Year
// @origin user

for (const id of db.listObjects()) { ... }
```

`script(name)` finds a script by name, ignoring case. Scripts in a read-only directory cannot be changed or deleted; the Scripts window offers Duplicate for them. With a library, `requestRun()` accepts a name instead of code.

## Switching functions off

Every function a script can reach can be switched off by the application, one by one:

| What | Call | Example |
|---|---|---|
| A method, built-ins included | `setMethodEnabled(name, bool)` | `engine->setMethodEnabled("ui.destroy", false);` |
| Every method of a group | `setMethodGroupEnabled(group, bool)` | `engine->setMethodGroupEnabled("UI", false);` |
| An extension, the whole object | `setExtensionEnabled(name, bool)` | `engine->setExtensionEnabled("gfx", false);` |
| One member of an extension | `setExtensionMemberEnabled(extension, member, bool)` | `engine->setExtensionMemberEnabled("gfx", "text", false);` |
| A namespace of an extension, with everything under it | `setExtensionMemberEnabled(extension, namespace, bool)` | `engine->setExtensionMemberEnabled("gfx", "draw", false);` |

A member is named by its path, as in `ScriptExtension::members()`: `"text"`, `"draw.star"`, or a namespace such as `"draw"` or `"ease"`. Switching a namespace off also covers members that are added to it later.

What is switched off:

- is left out of `apiDefinition()`;
- makes `check()` reject a script that uses it: `the method 'ui.destroy' is disabled`, `'gfx.text' is disabled`;
- is missing from runs that start later. A disabled member is `undefined` there (`typeof gfx.text`), so calling it fails the way calling `undefined` fails.

Runs that are already going keep what they started with.

Every switch is durable and by name: it may be set before the method or extension exists, and it survives the method being registered again or the extension being added again. Each is on by default.

**Precedence.** A method's own setting wins over its group's. For extensions, a member is there only when the extension, the member itself and every namespace above it are all enabled. Enabling a member never brings it back under a disabled extension or namespace. Each switch keeps its own setting for when the one above it comes back.

**Who decides.** The user can switch methods in the Scripts window, unless the application locks them with `setMethodUserConfigurable(name, false)` or `setMethodGroupUserConfigurable(group, false)` (see [Switches](#switches)). Extensions and their members are for the application alone. Requested runs have a further gate of their own: an extension reaches them only with `allowExtensionForRequestedRuns(name)`.

**Storing the choices.** `userSettings()` holds the user's method switches, for the application to store (see [Switches](#switches)). It does not hold the switches for extensions or extension members. An application that lets its user switch `gfx.text` stores that choice itself and sets it again at start.

## Switches

| What | By code | Locked against the user |
|---|---|---|
| Requested runs | `setEnabled(bool)` | `setEnabledUserConfigurable(false)` |
| What needs approval | `setApprovalRequired(kind, bool)`, `setApproval(preset)` | `setApprovalUserConfigurable(kind, false)`, or `(false)` for every kind |
| Each method | `setMethodEnabled`, `setMethodGroupEnabled` | `setMethodUserConfigurable`, `setMethodGroupUserConfigurable` |
| Extensions and their members | `setExtensionEnabled`, `setExtensionMemberEnabled` (see [Switching functions off](#switching-functions-off)) | Always locked: the application decides |
| Editing saved scripts in the Scripts window | `setUserMayEditScripts(bool)` | |
| Runner and debugger in the editor | `setDebuggerEnabled(bool)` | |

A switch that is locked is shown disabled in the Scripts window. A settings window of the application's own changes the switches through `setEnabledByUser(bool)`, `setApprovalRequiredByUser(kind, bool)` and `setMethodEnabledByUser(name, bool)`: they return false, and change nothing, for what is locked.

`userSettings()` returns the user's choices as JSON for the application to store; `applyUserSettings()` puts them back and skips what is locked:

```cpp
engine->applyUserSettings(QJsonDocument::fromJson(settings.value("scripting").toByteArray()).object());
...
settings.setValue("scripting", QJsonDocument(engine->userSettings()).toJson(QJsonDocument::Compact));
```

The stored object holds only what the user may change:

```json
{"enabled": true,
 "approval": {"new_reading": false, "new_changing": true, "saved_reading": false, "saved_changing": true, "dry_run": false},
 "methods": {"db.readObject": true, "db.setProperty": false}}
```

The names of the kinds are those of `ScriptEngine::scriptKindKey(kind)`.

## The Scripts window and the editor

Both are in ScriptHostWidgets (`#include "ScriptHostWidgets.h"`). `ScriptHost::ScriptsWidget` is a plain widget, for a settings dialog or a window of its own. `setScripting(engine)` connects it. Changes wait for `apply()` unless `setApplyImmediately(true)`; `changed()` is emitted when the user changed something, which is the moment to store `userSettings()`.

- **Switches**: "Allow (requester) to run scripts" and, under "Ask before running", one check box per kind of script.
- **Scripts**: the saved scripts. New, Edit, Duplicate, Delete, Open folder.
- **Methods**: every method with a check box; locked ones are greyed out.
- **Runs**: the runs going on now, each with its start, elapsed time and a Stop button - select one to see its run id (`Run #7`), arguments, code and live log; when it ends it stays shown with its result - and the scripts run in this session, with who started them, code, arguments, result and log.

The editor (`ScriptHost::ScriptEditorDialog`) is a window of its own: name, description, parameters, the code, and beside it the reference of the methods a script can call, with search. A double click inserts a call. It can be opened without the Scripts window:

```cpp
auto* editor = new ScriptHost::ScriptEditorDialog(engine, this);
editor->setAttribute(Qt::WA_DeleteOnClose);
editor->setScript(script);   // a ScriptLibrary::Script; a blank one for a new script
editor->show();
```

### Running and stepping

Check, Run and Dry run work on the code as it stands in the editor, saved or not. The editor's run goes on beside other runs - another editor's, the application's, a requested one - and its Stop button stops only its own.

Debug starts the script and stops before its first statement. Only one run can be in the debugger at a time; Debug while another is there says so in the status line. The current line is marked, and the Variables table shows what the script's variables hold there; a value that changed since the stop before is bold.

| Button | |
|---|---|
| Step | Runs the statement and stops before the next one, also inside functions of the script |
| Next call | Runs on to the next method call and shows it with its arguments; the Calls table gets the value it returned |
| Continue | Runs on to the next breakpoint (set by a click in the line-number margin) or to `pause("label")` in the script |

The engine has no debugger interface, so for a debug run the script is rewritten: a hidden call in front of every statement that starts a line. Stepping is therefore by line - a second statement on a line is not stopped at - and a variable appears from the line after its declaration on. A script whose statements the rewriting cannot tell apart is stepped call by call instead. Normal runs are not rewritten.

The same is available from code: `RunOptions::debug`, `statements`, `stepFromStart`, `breakpoints`, then `stepStatement()`, `stepRun()` (to the next call), `continueRun()` and the signals `runPaused(id, line, method, arguments, variables)` and `runCallFinished`. These act on the one run in the debugger; nothing happens without one. `variables` holds each visible variable as the text a debugger shows. Without `statements` a debug run is not rewritten and stops at calls only.

## More of the interface

What the sections above did not need.

| `ScriptEngine` | |
|---|---|
| `methods()`, `hasMethod(name)` | The registered methods |
| `check(code)` returns `Check` | `ok`; when not: `phase` (`syntax` or `check`), `line`, `message`, `didYouMean`. Always: `methods` and `changingMethods` the script uses, `dynamic` (it picks methods by computed names). `toJson()` gives the error as a result object |
| `RunOptions::external` | Marks the run as requested, in the record and in `runStarted`, and it gets only the events `allowEventForRequestedRuns()` allows. `requestRun()` sets it |
| `RunOptions::readOnlyOnly` | A call to a method that is not read-only stops the script (phase `approval`). `requestRun()` sets it for a script that runs unasked as a reading one |
| `RunOptions::timeoutMs`, `maxCalls` | This run's limits: -1 (default) the engine's `Limits`, 0 none. See [Running until stopped](#running-until-stopped) |
| `setBreakpoints(lines)` | Changes the breakpoints of the run in the debugger |
| `runs()`, `clearRuns()` | The finished runs of the session (the latest 100), oldest first, as `RunRecord`: `id`, `started`, `name`, `code`, `args`, `result`, `dryRun`, `external` |
| `setOutput(device)`, `output()` | Where log lines are written besides `runLog`. See [Output](#output) |
| `setApprovalHandler(handler)` | Decides requested runs that need approval. See [Approval](#approval) |
| `approvalHandler()` | The installed approval handler, empty without one |
| `postEvent(name, data)`, `postEvent(id, name, data)` | An event for every run with a handler for `name`, or for the one run. See [Events](#events-keys-mouse-and-your-own) |
| `allowEventForRequestedRuns(name, allow)`, `isEventAllowedForRequestedRuns(name)`, `isEventAllowedForRun(id, name)` | Which events requested runs get, and whether one run gets an event. See [Requested runs get no events](#requested-runs-get-no-events) |
| `callingRun()` | In a method's handler: the run that called it; 0 elsewhere |
| `abandon()` | Stops every run and waits for none: each ends at once with phase `cancelled` (one whose thread was over already with its own result), its callback called. A run whose thread has not ended yet is let go of and deletes itself when it does - for an exit that must not wait for a hanging script |
| `setShutdownTimeout(ms)`, `shutdownTimeout()` | How long the destructor waits for the stopped runs (default 3000 ms; negative: as long as it takes). The stop interrupts the JavaScript engine; a run still going after the timeout is let go of, as by `abandon()`, with a warning |
| `addExtension(extension)`, `removeExtension(name)`, `extensions()` | Objects of the application in every new run. See [Extensions](#extensions-objects-of-your-own) |
| `setExtensionEnabled(name, bool)`, `allowExtensionForRequestedRuns(name, allow)` | Which runs get an extension |

| `ScriptMethod` | |
|---|---|
| `signature()` | `db.readObject(id: string): { id: string, name: string }` |
| `declaration(indent, keyword)` | The TypeScript declaration with its comment, as in the definition |
| `nameSpace()`, `functionName()` | `db` and `readObject` of `db.readObject` |
| `parameterSchema()` | The parameters as a JSON schema |
| `static isValidName(name)` | An identifier, or two joined by a dot |
| `bindArguments(arguments, named, &error)` | The arguments of a call as the named input a handler gets, checked against the definition |

| `ScriptLibrary` | |
|---|---|
| `scripts()`, `script(name)`, `contains(name)` | The scripts sorted by name, as `Script`: `name`, `description`, `parameters` (`name`, `type`, `description`), `code`, `origin`, `filePath`, `readOnly` |
| `save(script, &error)`, `remove(name, &error)` | Into and out of the writable directory. False with the reason when that is not possible |
| `changed()` | Signal: a script was saved or removed |
| `static toFileText(script)`, `fromFileText(text, fallbackName)`, `fileBaseName(name)` | The file format, for an application that stores scripts elsewhere |

`origin` says who saved a script: `user`, `application` (from a read-only directory) or whatever a requester's save puts there - a script with another origin counts as new when it comes to approval.

| `ScriptsWidget` | |
|---|---|
| `setLockedVisible(false)` | Leaves locked methods out instead of greying them |
| `apply()`, `revert()`, `refresh()` | Hands the pending switches to the engine, drops them, reads everything again |
| Slots `newScript()`, `editScript(name)`, `duplicateScript(name)`, `deleteScript(name, confirm)`, `openFolder()` | What the buttons do, for an application's own menu |

| `ScriptEditorDialog` | |
|---|---|
| `setScript(script)`, `script()` | What it edits; what the fields hold now |
| `setReadOnly(bool)` | For a shipped script: run it, do not change it |
| Slots `checkScript()`, `runScript(dryRun)`, `debugScript()`, `step()`, `stepToCall()`, `continueRun()`, `stopRun()`, `save(askOnCheckFailure)` | What the buttons do |
| `breakpoints()`, `toggleBreakpoint(line)`, `pausedLine()`, `errorLine()`, `isOwnRunActive()` | The state of the editor and of the run it started |
| `saved(name)` | Signal: the script was saved into the library |

| ScriptHostWidgets functions | |
|---|---|
| `useApprovalDialog(engine, parent)` | Installs the approval dialog as the engine's approval handler. See [Approval](#approval) |
| `forwardInput(engine, widget)` | Posts the widget's keys and clicks as events, registers `input.mouse()`; returns the forwarder, delete it to stop. See [Keys and the mouse](#keys-and-the-mouse-forwardinput) |
| `attachCanvas(engine, target)` | A canvas over `target`: `gfx` for new runs; returns the `ScriptCanvas`, delete it to detach. See [the canvas](#drawing-over-the-window-the-canvas) |
| `exposeWidgets(engine, root)` | The `ui` methods for `root`'s widget tree; returns the `ScriptUi`, delete it to stop. See [Reading and changing the UI](#reading-and-changing-the-ui) |

| `ScriptUi` | |
|---|---|
| `static hideWidget(widget, hidden)` | Hides a widget and everything below it from scripts. See [What scripts see](#what-scripts-see) |
| `setTextReadable(bool)`, `isTextReadable()` | Off: scripts read no text. See [Privacy](#privacy-passwords-and-text) |
| `addWidgetFactory(className, factory)`, `removeWidgetClass(className)`, `widgetClasses()` | The classes `ui.create()` makes. See [Allowed classes](#allowed-classes) |
| `root()` | |

| `ScriptCanvas` | |
|---|---|
| `addImage(name, image)`, `removeImage(name)`, `images()` | Images scripts draw by name. See [Images](#images) |
| `addDrawFunction(name, painter, declaration, bounds)`, `removeDrawFunction(name)`, `drawFunctions()` | `gfx.draw.<name>`. See [Drawing functions of the application](#drawing-functions-of-the-application) |
| `setAllowedForRequestedRuns(bool)`, `isAllowedForRequestedRuns()` | `gfx` and `"resize"` for requested runs |
| `layers()` | The runs with a layer, in paint order |
| `target()`, `engine()` | |
| Signal `presented(id, dirty)` | A run's frame reached the canvas; `dirty` is the area repainted for it |

Every control of the two widgets and of the approval dialog has an object name that starts with `scripthost_`, for tests and for tools that address widgets by name. The lists are in the headers.

## Signals

Every `run*` signal names its run first.

| Signal | |
|---|---|
| `runStarted(id, name, external)` | A run began; `external` for `requestRun()` |
| `runLog(id, text)` | A `log()`, `print()` or `console.log()` line |
| `runProgress(id, done, total, text)` | A `progress()` call |
| `runFinished(id, result)` | The result object; the run is no longer active |
| `runPaused(id, line, method, arguments, variables)`, `runCallFinished(id, line, method, arguments, value, error)` | Debugger |
| `runsChanged()` | `runs()` changed |
| `enabledChanged(bool)`, `methodsChanged()`, `settingsChanged()` | Switches and locks |

## New in 2.5

2.5 makes anchors a part of the API, for more than the canvas:

- [Anchors for the application](#anchors-for-the-application): `Anchor`, `AnchorPlace` and `AnchorWatcher` place anything an application lays over its widgets on an item, follow it and cut it where the view cuts it. `ItemGeometry` is public.
- `ItemGeometry::registerProvider()`: the application's own widgets get refs that work in gfx, `ui` and every `Anchor`.
- [Item anchors](#item-anchors) take `at` (a point) and `rect` (a rectangle) in the widget's coordinates, and `follow: "item"`, which keeps a shape on an item of a table, tree or list when it is sorted or filtered.

Nothing changes for existing scripts.

## New in 2.4

2.4 lets scripts find and mark what lies inside a widget:

- [Positions inside widgets](#positions-inside-widgets): `ui.items()` lists the cells, rows, tabs, actions, style parts and graphics items of a widget, each with a `ref` and its rectangles; `ui.itemAt()`, `ui.textGeometry()` and `ui.popups()` find items, text and open popups; `ui.map()` and `ui.window()` convert coordinates and describe windows.
- Nodes carry `visibleRect` and `clipped`, and `window` for a widget in another window; `ui.info()` adds `covered`, `coveredBy` and `scroll`. See [What is really visible](#what-is-really-visible).
- [Item anchors](#item-anchors): canvas shapes on a cell, a tab, a part or a range of text, `{widget, ...ref}`, which follow scrolling and resizing and are cut where the view cuts the item (`clip`).

The `ui` methods are now 40. Nothing changes for existing scripts.

## New in 2.3

2.3 lets scripts work with the application's widgets, and lets the application switch every function off on its own:

- [Reading and changing the UI](#reading-and-changing-the-ui) (ScriptHostWidgets): `exposeWidgets(engine, root)` gives scripts the `ui` methods. They read the widget tree, change widgets and layouts, and undo their changes with `ui.restore()`.
- [Building dialogs from scripts](#building-dialogs-from-scripts): `ui.create()` and `ui.exec()`, and widget signals as events with `ui.connect()`.
- [Switching functions off](#switching-functions-off): the members of an extension can be switched one by one (`setExtensionMemberEnabled`).
- `isEventAllowedForRun(id, name)`: the event opt-in of one run, as it was when the run started, for method handlers that apply it. See [Requested runs get no events](#requested-runs-get-no-events).

Two behaviours changed:

- **Arguments.** A single object passed to a method whose first parameter has the type `object` is now that first argument, also when the method has more parameters. Before, it was taken as named arguments. See [Defining a method](#defining-a-method).
- **Events for requested runs.** An allowed event name now also covers the names that start with it and a colon: allowing `"sensor"` also allows `"sensor:temperature"`. See [Requested runs get no events](#requested-runs-get-no-events).

## New in 2.2

Nothing breaks; 2.2 adds drawing and extensions:

- [The canvas](#drawing-over-the-window-the-canvas) (ScriptHostWidgets): `attachCanvas(engine, widget)` gives scripts `gfx` - shapes, text, paths, gradients, transforms, images, shapes that follow widgets, a frame loop and helpers for games, and drawing functions of the application.
- [Extensions](#extensions-objects-of-your-own): `ScriptExtension` and `addExtension()` add an object of the application to every run, called on the script's thread.
- Events and the callbacks of an extension take turns, so a frame loop cannot hold back keys and clicks.

## New in 2.1

Nothing breaks; 2.1 adds [events](#events-keys-mouse-and-your-own):

- `on(name, fn)` and `off(name[, fn])` in scripts; `postEvent(name, data)` and `postEvent(id, name, data)` in the application.
- `forwardInput(engine, widget)` (ScriptHostWidgets): `"key"` and `"mouse"` events, and `input.mouse()` for the pointer.
- `allowEventForRequestedRuns(name)` / `isEventAllowedForRequestedRuns(name)`: requested runs get no events unless allowed.
- `callingRun()`: the run whose method call a handler serves.

## Migrating from 1.x to 2.0

Version 2.0 runs several scripts at once and splits the widgets off into a library of their own. Each change below breaks code written for 1.x.

**`run()` returns a `RunId`, not `bool`.** 0 means the run did not start.

```cpp
// 1.x
if (!engine->run(code, options, done)) { ... }
// 2.0
const ScriptHost::ScriptEngine::RunId id = engine->run(code, options, done);
if (id == 0) { ... }
```

**`stop()` and `isExternalRun()` take the run.** `stopAll()` stops every run.

```cpp
// 1.x
engine->stop();
if (engine->isExternalRun()) { ... }
// 2.0
engine->stop(id);            // or engine->stopAll();
if (engine->isExternalRun(id)) { ... }
```

`isRunning()` stays and means "any run"; `isRunning(id)` asks about one.

**Every `run*` signal has the `RunId` first.** Lambdas and slots get one more parameter.

```cpp
// 1.x
connect(engine, &ScriptHost::ScriptEngine::runLog, this, [this](const QString& text) { ... });
connect(engine, &ScriptHost::ScriptEngine::runFinished, this, [this](const QJsonObject& result) { ... });
// 2.0
connect(engine, &ScriptHost::ScriptEngine::runLog, this,
        [this](ScriptHost::ScriptEngine::RunId id, const QString& text) { ... });
connect(engine, &ScriptHost::ScriptEngine::runFinished, this,
        [this](ScriptHost::ScriptEngine::RunId id, const QJsonObject& result) { ... });
```

The same for `runStarted`, `runProgress`, `runPaused` and `runCallFinished`.

**A second run no longer fails.** In 1.x a run while another was going on failed with phase `unavailable`; now it starts, up to `Limits::maxConcurrentRuns` (default 8). Code that relies on one run at a time sets the cap:

```cpp
ScriptHost::ScriptEngine::Limits limits = engine->limits();
limits.maxConcurrentRuns = 1;
engine->setLimits(limits);
```

**The widgets are a library of their own.** `ScriptHost.h` no longer includes `ScriptsWidget.h` and `ScriptEditorDialog.h`.

```cpp
// 1.x
#include "ScriptHost.h"
// 2.0, in an application that uses the widgets
#include "ScriptHostWidgets.h"
```

In CMake, link `ScriptHostWidgets_static` (or `_shared`) besides the engine. `ScriptHost.cmake` does that by default.

**`setDialogParent()` is gone, and there is no default approval dialog.** In 1.x a requested run that needed approval opened a built-in dialog. The engine now has no window; the application installs one:

```cpp
// 1.x
engine->setDialogParent(mainWindow);
// 2.0
#include "ScriptHostWidgets.h"
ScriptHost::useApprovalDialog(engine, mainWindow);
```

Without a handler (`useApprovalDialog` or `setApprovalHandler`) a requested run that needs approval fails with phase `approval`. `setApprovalHandler(nullptr)` no longer brings the dialog back; it removes the handler.

**New, and not breaking:** `setTimeout`, `setInterval`, `clearTimeout`, `clearInterval`, `print` and `console.log` in scripts; `RunOptions::timeoutMs` and `maxCalls`; `Limits::maxConcurrentRuns`; `activeRuns()`, `activeRun(id)`, `RunRecord::id`; `setOutput()`.
