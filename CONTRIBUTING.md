# Contributing to vkmEngine

Thank you for wanting to help. This page is for changing the engine itself. If you are making a game with it, [Getting started](docs/getting-started.md) is what you want, and a bug or a question goes in an [issue](https://github.com/V-KMilev/vkmEngine/issues).

A change to one of [the engine's own libraries](docs/modules.md#the-engines-own-libraries) goes to that library's repository, whose CONTRIBUTING.md says how. Then a commit in the engine [moves the pin](docs/modules.md#how-a-library-gets-here).

## Before you write code

Open an issue for anything bigger than a fix, so that its shape is agreed before the work is done. Read [Architecture](docs/core/architecture.md) first, above all [what must stay true](docs/core/architecture.md#what-must-stay-true).

## Build and test

[Building the engine](docs/tools/building.md) says what to install, how to clone and how to build. Then run the tests:

```sh
ctest --test-dir build --output-on-failure
```

[Testing and measuring](docs/tools/testing.md) says how to run one part of them, and how to measure a change.

The `docs` test checks more than the pages. It also holds the code to the rules that the pages state, with a check for each rule. It needs no build, so run it often: `python3 tests/docs/check_docs.py`.

## What a pull request needs

- **A build without warnings, and tests that pass.** One of them is new, and you saw it fail without your change ([Add a test](docs/recipes/add-a-test.md)).
- **A look at the result.** You ran the engine and used what you changed.
- **The docs,** changed in the same commit.
- **A measurement,** when the change is about speed ([Measuring a change](docs/tools/testing.md#measuring-a-change)).
- **The owner's agreement,** when the format of a scene, a prefab, a project or a cooked file changes.

CI does not run on a pull request by itself. The owner starts it by hand, and it builds and tests with GCC and Clang, on Linux and on Windows ([CI and releases](docs/tools/building.md#ci-and-releases)).

A commit message is lowercase `type(scope): summary` under 72 characters, then a few lines on what the change does as a whole and why. The diff says the rest. One subject per pull request, in as few commits as tell it.

## How the code looks

Match the files around your change. No tool formats the code, so a review checks these, and the `docs` test checks those that a machine can judge:

- **Files:** `#pragma once`, ASCII, 4 spaces, opening brace on the same line, 110 columns. In a `.cpp` the own header comes first, then standard, third-party and local includes, each group apart.
- **Names:** PascalCase types, camelCase functions and locals, UPPER_SNAKE_CASE constants, snake_case files, and American spelling (`color`).
- **Classes and structs:** a struct is data, with bare members. A class has behavior and hides state: `m_` members, data last in a `private:` section of its own, every override marked `override`, and all five special members written out.
- **Functions:** in `src/` and `app/`, named with the verb that a reader would search for. Past sixty lines one is often several, so the `docs` test lists each of those, and fails nothing. The words that their names may not have, such as `hold` or `take`, are `METAPHORS` in `tests/docs/check_docs.py`.
- **Helpers:** a function only one `.cpp` uses sits in an anonymous namespace, not `static`.
- **Lists:** a parameter, argument or braced list sits on one line when it fits, and otherwise breaks whole, one item per line, with no comment inside an argument list.
- **Random numbers:** each draw is a statement of its own. The compiler chooses the order in which a call's arguments run, so with two draws in one call the same seed can give two worlds.
- **Comments:** few and short. A comment says what a reader would otherwise ask, and states what is true, never what used to be. A long explanation belongs in `docs/`.
- **Doc comments:** on the declaration in a header, not in a `.cpp`, with a summary of one sentence. A member's note is a `///<` beside it, and a reflected field's is the tip in its `VKM_F`.

[Architecture](docs/core/architecture.md#where-new-code-goes) says where new code belongs, and the [recipes](docs/recipes.md#working-on-the-engine) go through the common changes, such as adding a component, a system or a render pass.

## How the docs are kept

The docs are in levels, so that a newcomer reads little and an expert finds everything. A page's place says its level:

| Level | Where | What it holds | Size |
|---|---|---|---|
| 0 | `docs/README.md` | The whole engine: its parts, and what a frame does | One screen |
| 1 | `docs/<part>.md` | One part: what it is for, its main ideas, what it talks to, where its code is | Two screens |
| 2 | `docs/<part>/<topic>.md` | One topic whole: `using.md` for a game, `inside.md` for the engine | What it needs |
| 3 | The comments in the headers, and the API reference | One class or function | |

The [recipes](docs/recipes.md) stand beside the levels, a task on one screen each. The lists in `docs/reference/` are made from the code.

- **A fact is in one place,** at the level where a reader needs it first. Other pages link it.
- **Every page is reached by a link from the level above,** and opens with a paragraph in plain words, without names from the code. Levels 0 and 1 are in plain words throughout.
- **A page says what is true now.** It has no history and no plans, names no computer, and gives no measured times.
- **Code in a page is quoted from the tree** where it can be. The line `<!-- snippet: <file> -->` above a block names the file it is from.
- **Run `python3 tests/docs/reference.py`** after you add a system, a component, a setting or a job, or change the comment of one. It writes `docs/reference/` again.

The `docs` test checks all of this that a machine can judge.

## The license

vkmEngine is source-available under the [vkmEngine License](LICENSE), not an open-source license. By submitting a contribution you grant the licensor the license its Contributions section describes, and confirm the work is yours to give. Changed engine code may be shared only as a contribution to the repository of the code you changed, here or a library's, or in a fork within that repository's GitHub fork network.
