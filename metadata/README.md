# The latest version of each program

Resume reads its own file to know whether there is a new version, which release it is in, and the SHA-256 its download
must have:

| File | Who reads it |
|---|---|
| `3ds.txt` | The app, on the consoles |
| `windows.txt`, `linux.txt` | Resume for PC |

They are apart so that a new version for one of them isn't offered to the others. Don't edit them by hand:
`update.py` fills them in from a release that is already published ([how to release](../docs/development.md#releasing)).
