# 01–03 · Run a tree and install the SDK

[Handbook](../README.md) · [简体中文](../../zh-CN/getting-started/README.md)

**01 Understand the unit of work.** A tree defines the steps. A submission creates a task with its own part ID and state. Two inspections can request the same camera. Their resource declarations decide whether access may overlap. The host owns device connections. Studio can connect later.

**02 Build from source.** Use Linux with Git, Make, a C++17 compiler and CMake 3.16+. The default Full build includes the tools used below. BehaviorTree.CPP is vendored. If you have a checkout, start at line three. Run subsequent commands from the repository root.

If your checkout lacks `examples/learning`, run `git switch feature/m11-p0-docs` before building.

```bash
git clone https://github.com/Super-DDG/NebulaBT.git
cd NebulaBT
cmake --preset release
cmake --build --preset release --target hello_tree -j 4
./build/release/examples/hello_tree/hello_tree
```

**03 Read the output.** Expect `hello, nebula!`, then `hello, world!` and a JSON report. Change the `user` parameter in [main.cpp](../../../examples/hello_tree/main.cpp) and rebuild hello_tree. Only the first line changes. It reads a blackboard key while the second uses an XML literal.


For a system-wide install, replace the staging prefix with `/usr/local` and use `sudo`:

```bash
sudo cmake --install build/release --prefix /usr/local
```

Use `$HOME/.local` when you do not have administrator access. See the [release and upgrade policy](../../RELEASE.md).

## Install locally

The following standalone consumer links only the installed SDK. Build all default targets before installing. CMake copies the XML into the run directory.

```bash
cmake --build --preset release -j 4
cmake --install build/release --prefix "$PWD/build/sdk"
cmake -S examples/learning -B build/learning -DCMAKE_PREFIX_PATH="$PWD/build/sdk"
cmake --build build/learning -j 3
ctest --test-dir build/learning --output-on-failure
```

Continue after `100% tests passed`. For an existing project, adapt the package lookup and target link lines in the [CMake example](../../../examples/learning/CMakeLists.txt). See the [minimal consumer](../../tutorials/en/README.md#install) for a single executable.

---

[04–09 · Create an inspection ticket](../tutorials/actions.md) →
