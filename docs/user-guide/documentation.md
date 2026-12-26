# Documentation

This site is generated from three sources:

| Part | Source | Answers |
|---|---|---|
| User guide | `docs/user-guide` | How do I operate this? |
| Programming guide | `docs/programming-guide` | Which part do I use, what are the rules, and why? |
| API reference | Comments in the public headers | What exactly does this function do? |

## Viewing it

```powershell
./docs.bat
```

This builds everything and serves it at <http://127.0.0.1:8000>. Pages reload when you save a file in `docs`. Stop it with
Ctrl+C. Run it again to update the API reference.

The first run needs Python 3.10 or later and downloads Doxygen, MkDocs and the Material theme into `cmake-build/docs`. Nothing is
installed on the system.

| Command | Effect |
|---|---|
| `docs.bat` | Build and serve locally |
| `docs.bat serve --host 0.0.0.0 --port 8080` | Serve for other computers on the network |
| `docs.bat build` | Write a static site to `cmake-build/docs/site`, and fail on broken links |
| `docs.bat serve --skip-api` | Start faster by reusing the last API reference |

The built-in server is meant for a trusted local network. To publish the documentation, copy `cmake-build/docs/site` to any web
server.

## Writing documentation

Change documentation together with the code. Write each fact in one place and link to it.

- Behavior of one function or type, including parameters and thread safety: a comment in the header.
- Choosing between types, rules across types, workflows, reasons: the programming guide.
- Anything for people who don't write C++: the user guide.

New pages must be added to `nav` in `mkdocs.yml`. Run `docs.bat build` before you commit.

### Links

| From | To | Write |
|---|---|---|
| Guide | Another page | A normal relative link: `[Jobs](../core/jobs.md#waiting)` |
| Guide | API | The name in backticks, such as `` `Threading::Mutex` ``. It becomes a link if the name is unique. |
| Guide | API, with other text or an ambiguous name | `[the mutex](api:FE::Threading::Mutex)` |
| Header comment | API | The name; Doxygen links it |
| Header comment | Guide | `@guide{programming-guide/core/threading,Threading}`: the path without `.md`, then the text |

### Comments

```cpp
//! @brief Read a range of the source.
//!
//! @param destination The memory to write the data to.
//! @param sourceOffset The offset from the beginning of the source.
//!
//! @return The number of bytes read.
```

Say what the name doesn't: units, ownership, valid ranges, threads, failure. The [coverage page](../api-reference/coverage.md) lists
public names without a description.

## How it is built

`docs.bat` calls `scripts/docs/build_docs.py`. Doxygen writes HTML pages and XML. MkDocs builds the guides, and
`scripts/docs/mkdocs_hooks.py` reads the XML to create the overview pages of the reference and to resolve links to it. A new module must
be added to the `MODULES` table in that file and to `INPUT` in `scripts/docs/Doxyfile`.
