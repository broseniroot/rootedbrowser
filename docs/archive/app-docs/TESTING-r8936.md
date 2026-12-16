# r8936 regression testing

> Historical summary. Consult the [complete original record](https://github.com/broseniroot/rootedbrowser/blob/5c24980b8d886d26a956c30c677966fce5d1cf62/docs/archive/app-docs/TESTING-r8936.md) for the exact revision, evidence and earlier instructions.

The recorded offline environment used Debian 12, Python 3.12.14, Node 24.21.0, GCC 12.2 and Playwright 1.63.0 with Chromium 153.0.8010.12. The scripts were run from app with a C++17 compiler available.

Review the offline and browser results independently of Windows acceptance. Exercise password suggestions, import feedback, downloads, navigation and address-bar selection in the native build. Check the actual profile data and browser process lifecycle on a disposable account.

Direct import of App-Bound v20 data was a distinct limitation. Reporting unavailable entries must not be interpreted as successful import. Use current test requirements when reproducing against a newer checkout.

## Original examples

```sh
python -m pip install -r tests/requirements.txt
npm --prefix tests ci
cd tests
npx playwright install --with-deps chromium
cd ..
python ui-source/build.py .
python tests/run_revision_checks.py --group offline
python tests/run_revision_checks.py --group syntax
python tests/run_revision_checks.py --group browser
```

```text
cmake -S app -B build -A x64 -DCEF_ROOT="C:/path/to/cef_binary_144.0.34+g8fc21c8+chromium-144.0.7559.261_windows64_minimal"
cmake --build build --config Release
```
