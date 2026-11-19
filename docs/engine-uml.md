# MorpheusEngine in UML

Date: 2026-11-19. Drawn from the headers under src/ and the CMake link lines at commit c38e6b6. The architecture spec
(docs/superpowers/specs/2026-10-27-morpheus-cpp-architecture-design.md) is the reference; these diagrams are a map of
the code as it is. The Mermaid blocks render on GitHub and in most Markdown previews.

## Reading the arrows

The package diagram (1) has one kind of arrow: a plain solid arrow from a module to a module it depends on (links to).
The class diagrams (2 and 3) use six kinds of UML relationship. The arrowhead or diamond always sits at the end of the
"bigger" or "more general" side: the parent, the interface, the owner, or the thing used.

| Drawn as | Mermaid | UML name | Reads as | In C++ here |
|---|---|---|---|---|
| solid line, hollow triangle | `A <\|-- B` | inheritance (generalization) | B is a kind of A | `class LlmBackend : public Tokenizer` |
| dashed line, hollow triangle | `A <\|.. B` | realization | B implements interface A | `class SlotBackend final : public inference::LlmBackend` |
| solid line, filled diamond | `A *-- B` | composition | A owns B; B dies with A | a member by value or a `std::unique_ptr` / `std::optional` member |
| solid line, hollow diamond | `A o-- B` | aggregation | A holds B but does not own it | a raw pointer member (`_pBackend`), not owned |
| solid line, open arrowhead | `A --> B` | association | A knows about B and talks to it | a `std::shared_ptr` member or a lasting reference |
| dashed line, open arrowhead | `A ..> B` | dependency | A uses B for a while | a local object, a parameter, or a short-lived call |

The same six, drawn the way Mermaid draws them (the class names are placeholders):

```mermaid
classDiagram
  direction LR
  Parent <|-- Child : inheritance
  Interface <|.. Implementation : realization
  Owner *-- Part : composition
  Holder o-- Borrowed : aggregation
  Caller --> Service : association
  User ..> Helper : dependency
```

A label on a line (for example `wraps` or `per turn`) says what the relationship is for; it does not change its kind.

## 1. Packages

Each arrow reads "depends on" (a CMake link). Dependencies only flow downward. Edges a module already has through
another are left out: `turn` reaches `core` and `inference` through `context`, and `app/model` reaches `grammar`
through `turn`. `inference` links nothing: it uses only core/Errors.h, which is header-only.

```mermaid
flowchart TB
  subgraph EXE["Executables"]
    app_exe["morpheus (app, SDL3)"]
    server_exe["morpheus_server"]
    play_exe["morpheus_play / morpheus_probe"]
  end
  subgraph HOSTS["Hosts of the engine"]
    appui["app/ui: ImGui windows"]
    appmodel["app/model: AppController, ModelSeat"]
    server["server: Api, RunWorker, SlotPool"]
  end
  subgraph BACK["Backends"]
    llama["llama: LlamaCppBackend"]
    llamaserver["llamaserver: LlamaServerBackend"]
  end
  subgraph ENGINE["Engine libraries"]
    turn["turn: Session, HostedSession, Worker"]
    context["context: PromptBuilder"]
    store["store: RunStore, SQLite"]
    grammar["grammar: GBNF, FromSchema, Check"]
    inference["inference: LlmBackend interfaces"]
    core["core: World, StateSchema, Changes, Dice"]
  end
  app_exe --> appui
  app_exe --> llama
  app_exe --> llamaserver
  server_exe --> server
  play_exe --> turn
  play_exe --> llama
  play_exe --> llamaserver
  appui --> appmodel
  appmodel --> turn
  server --> turn
  server --> llamaserver
  llama --> inference
  llama --> core
  llamaserver --> inference
  llamaserver --> core
  turn --> context
  turn --> store
  turn --> grammar
  context --> inference
  context --> core
  store --> core
  grammar --> core
```

## 2. The model interface and its implementations

Every model call goes through `inference::LlmBackend`, the union of `Tokenizer`, `ChatModel` and `Embedder`. Two
implementations talk to a model; three wrap another backend, which is how the model seat (app), replay recording
(turn) and llama-server slots (server) fit in without the engine knowing.

```mermaid
classDiagram
  direction TB
  class Tokenizer {
    <<interface>>
    +CountTokens(text) int
    +CountPromptTokens(prompt) int
    +ContextSize() int
  }
  class ChatModel {
    <<interface>>
    +Complete(prompt, spec, onToken, stop) Completion
    +SaveState() bytes
    +RestoreState(bytes)
  }
  class Embedder {
    <<interface>>
    +Embed(texts, purpose) vectors
    +EmbeddingModelId() string
  }
  class LlmBackend {
    <<interface>>
  }
  class LlamaCppBackend {
    llama.cpp in process
  }
  class LlamaServerBackend {
    HTTP to llama-server
  }
  class SlotBackend {
    -_slot int
    +SetSlot(slot)
  }
  class ModelSeatBackend {
    -_pInner unique_ptr
    -_pSeat shared_ptr
  }
  class RecordingBackend {
    -_replies map~CallKind, texts~
    +RollBack(mark)
  }
  class ModelSeat {
    +per-call Human / Draft / Model
    +pending SeatRequest
  }
  class SlotPool {
    +Acquire(key) int
    +Release(key)
  }
  Tokenizer <|-- LlmBackend
  ChatModel <|-- LlmBackend
  Embedder <|-- LlmBackend
  LlmBackend <|.. LlamaCppBackend
  LlmBackend <|.. LlamaServerBackend
  LlmBackend <|.. SlotBackend
  LlmBackend <|.. ModelSeatBackend
  LlmBackend <|.. RecordingBackend
  SlotBackend o-- LlmBackend : wraps
  ModelSeatBackend *-- LlmBackend : owns the real one
  RecordingBackend o-- LlmBackend : wraps
  ModelSeatBackend --> ModelSeat : asks the human
  SlotBackend ..> SlotPool : slot from
```

| Class | Module | Role |
|---|---|---|
| `LlamaCppBackend` | src/llama | llama.cpp in process (`dev`, `linux-release`) |
| `LlamaServerBackend` | src/llamaserver | a llama-server over HTTP, every preset |
| `SlotBackend` | src/server | pins each call to one llama-server slot (one per conversation, slot 0 for folding) |
| `ModelSeatBackend` | src/app/model | hands `Complete` to the human per call kind; the rest passes through |
| `RecordingBackend` | src/turn (Replay.h) | records replies by call kind, for replay fixtures |

## 3. Runtime composition

Filled diamond: owns. Hollow diamond: a pointer it does not own. Dashed arrow: uses for a while (per turn or per
speaker); see "Reading the arrows" above. The app (left) runs one run of Morpheus's own game on a worker thread behind a command/event queue. The server (right)
runs many hosted runs, one thread each, with the world sent by the host as data. Both sessions build on `RunStore`,
`MemoryIndex`, `MemoryUpkeep` and `LlmBackend`.

```mermaid
classDiagram
  direction TB
  class AppController {
    +Frame()
    +NewRun() / ContinueRun()
    +Submit(text) / Undo() / Regenerate()
  }
  class RunModel {
    history, state, memory
    +Apply(event)
  }
  class EngineHost {
    +Start(settings)
    +Poll()
  }
  class Worker {
    commands and events queues
    +Post(command)
    +PollEvents()
    +Cancel()
  }
  class Session {
    +RunTurn(input) TurnRecord
    +Undo() / Regenerate()
    +Maintain(stop) bool
  }
  class HttpServer {
    cpp-httplib, SSE
    +Start(port)
  }
  class Api {
    +Handle(method, path, body)
  }
  class RunRegistry {
    +Open(runId, data, seed)
    +StopAll()
  }
  class RunWorker {
    one thread per run
    +Post(job, preempt)
    +Reopen(data, seed)
  }
  class HostedSession {
    +StartConversation()
    +RunTurn(request) HostedTurn
    +ShareMemories() / Rewind()
    +Maintain(stop, yield)
  }
  class HostedWorld {
    actions, observation schema, lore
    +Observe(observation)
    +ProposalGrammar()
    +Adjudicate(schema, text)
  }
  class World {
    rules, lore, stats, scene
    StateSchema schema
  }
  class RunStore {
    one SQLite file per run
    +CommitTurn() / StateAt()
    +AddSummary() / Embeddings()
  }
  class MemoryIndex {
    +SyncLore() / SyncHistory()
    +Retrieve(query) hits
  }
  class MemoryUpkeep {
    +Fit() / Settle()
    +FoldOldest() / Condense()
  }
  class LlmBackend {
    <<interface>>
  }
  AppController *-- EngineHost
  AppController *-- RunModel
  EngineHost *-- LlmBackend
  EngineHost *-- Worker
  Worker *-- Session : optional
  Worker o-- LlmBackend
  HttpServer o-- Api
  Api o-- RunRegistry
  RunRegistry *-- RunWorker : map by run id
  RunWorker *-- HostedSession : optional
  RunWorker *-- LlmBackend : via SlotBackend
  Session *-- World
  Session *-- RunStore
  Session *-- MemoryIndex
  Session o-- LlmBackend
  Session ..> MemoryUpkeep : per turn
  HostedSession *-- HostedWorld
  HostedSession *-- RunStore
  HostedSession *-- MemoryIndex
  HostedSession o-- LlmBackend
  HostedSession ..> MemoryUpkeep : per speaker
```

## What the diagrams leave out

- The turn pipeline is mostly free functions, not classes: `ParseResolveOutput` and `ApplyProposal`
  (turn/Resolve.h), `BuildResolveGrammar` (turn/ResolveGrammar.h), `AssembleResolvePrompt` and `AssembleHostedPrompt`
  (context/PromptBuilder.h), `ApplyChanges` (core/Changes.h), `RollCheck` (core/Dice.h), and the summarize and
  condense calls (turn/Folding.h). `Session` and `HostedSession` call them in order.
- Data-only structs: `TurnRecord`, `Summary`, `Assembly`, `HostData`, `Observation`, `Settings`.
- The ImGui windows (`PlayWindow`, `StateWindow`, `ModelSeatWindow` and the rest, src/app/ui/Windows.h), each drawn
  from an `AppController&`.
- `EngineHost` gets its backend from a factory; with the model seat on, that backend is a `ModelSeatBackend` around the
  real one. `RunWorker` owns the real backend (`_pModels`) and gives its session a `SlotBackend` around it.
