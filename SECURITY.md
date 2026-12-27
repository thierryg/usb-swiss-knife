# Security policy

Report a vulnerability privately to the maintainer, not in a public issue. Give the version, the distribution, and the steps to
reproduce the problem. `usb-swiss-knife-cli report FILE` creates a report without serial numbers or names.

These problems are especially important:

- an operation on another drive than the selected one;
- a way to run a command, or to read or write a file, with the rights of root through the helper;
- a passphrase in a log, an argument list or a file;
- a success that is announced without a real verification.

The security model is described in [docs/architecture.md](docs/architecture.md#security). Only the latest version receives corrections.
