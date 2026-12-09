# Python bindings

Build the native shared library, then set `CXX_TEMPLATE_LIBRARY` to its full
path. Run `uv sync --locked` to install the project and its test dependencies,
then `uv run pytest` to run the test with two pytest-xdist workers.

```python
from itertools import islice
from cxx_template import Primes, nth

assert nth(1001) == 7927
with Primes() as primes:
    for prime in islice(primes, 10):
        print(prime)
```

`Primes` obtains each value on demand. Its context manager closes the native
iterator even if iteration stops early. Without a context manager, call `close`
when finished. `nth` and `Primes` raise `NativeError` for native errors.
