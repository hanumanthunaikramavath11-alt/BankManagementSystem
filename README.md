# Bank Management System

[![C++ CI](https://github.com/hanumanthunaikramavath11-alt/BankManagementSystem/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/hanumanthunaikramavath11-alt/BankManagementSystem/actions/workflows/ci.yml)

A C++17 command-line banking simulator built to demonstrate **object-oriented programming,
data structures, authorization, transaction invariants, persistence and testing**.
It uses INR as the display currency and entirely synthetic data. It does not connect
to real bank accounts, process real payments or provide production-grade banking security.

## Features

| Customer (9 menu actions) | Employee (11 menu actions) |
| --- | --- |
| Open own account | List registered customers |
| List own accounts | List all accounts |
| Check balance and status | Search account by ID |
| Deposit | Open account for a customer |
| Withdraw | Freeze account |
| Transfer between active accounts | Unfreeze account |
| View recent transaction statement | Close zero-balance account |
| Submit a service request | View account statement |
| Track own service requests | List service requests |
| | Process the oldest pending request |
| | View system statistics |

There are 20 role-specific actions across the authenticated menus, in addition to
customer registration, login, logout and first-run employee setup.

- One initial Employee administrator is set up interactively, not hard-coded.
- Customers can see and operate only their own accounts; an employee manages
  accounts and service requests, but cannot originate customer financial transactions.
- Transfers post one ledger record, update both accounts, and appear in both histories.
- Amounts are stored as signed 64-bit integers in paise. No floating-point arithmetic is used.
- Negative/zero amounts, overdrafts, balance-limit violations, frozen accounts and
  invalid operations are rejected before recording the transaction.
- Service requests are processed FIFO with approve/reject decisions and employee comments.
- Every successful mutation in the interactive app is saved to a local snapshot;
  loading validates records and recomputes balances from the ledger.

## Architecture

```text
                   Terminal UI (main.cpp)
                            |
                 Bank service / role checks
                  /        |         \
              Users      Accounts    Requests
             Hash Map     AVL BST    FIFO Queue
                            |
                  Transaction journal (vector)
                            |
                  Per-account LIFO stacks
                            |
            Versioned text snapshot (bank.db)
```

| Structure | Purpose | Complexity |
| --- | --- | --- |
| Custom AVL BST | Account insertion and search, sorted listing | `O(log A)` insert/search; `O(A)` traversal |
| std::unordered_map | User lookup and account-to-stack lookup | Average `O(1)` lookup, excluding hashing passwords |
| std::vector | Chronological transaction and request records | Amortized `O(1)` append |
| std::stack | Per-account index stack, newest transaction first | Amortized `O(1)` push; history retrieval copies the account's stack, `O(H)` |
| std::queue | Pending requests in submission order | `O(1)` enqueue/dequeue |

`A` is the number of accounts and `H` is the number of transactions involving the
selected account. The role-filtered account list scans the tree in sorted order.
Service calls do not do I/O; interactive writes additionally serialize the full
snapshot, so their end-to-end cost grows with the stored dataset. Account IDs are
sequential, so AVL rotations prevent the degeneration of a plain BST into a linked list.

## Getting started (Ubuntu / WSL)

Install dependencies once:

```bash
sudo apt update
sudo apt install -y build-essential cmake libssl-dev unzip
```

### CMake

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 2
ctest --test-dir build --output-on-failure
./build/bank_app
```

### Make (alternative if CMake is unavailable)

```bash
make -j2
make test
./build/bank_app
```

On the first launch choose an employee username and password (8+ characters).
Then choose **Register customer**, enter another username and password, and log in
as that customer. Open an account, deposit a synthetic amount, withdraw or make
a transfer to a second active account. Submit a request, log out, and log in as the
employee to process the queue. Run the application again to confirm data was saved.

The default database is `data/bank.db`. To use a separate test database:

```bash
./build/bank_app --data data/demo.db
```

Never store actual banking credentials or personally identifiable information in
this educational simulator. Database files and build artifacts are gitignored.

## Automated testing and benchmark

```bash
./build/bank_tests                     # 27 service tests
bash tests/smoke.sh ./build/bank_app   # CLI workflow test
./build/bank_benchmark
```

The automated suite checks credential verification, role/ownership authorization,
all AVL rotations, monetary parsing, invalid operations, balance conservation,
LIFO history, freezing and closing accounts, FIFO request processing, persistence,
password hashing and detection of inconsistent/truncated data.

The benchmark creates **120 synthetic customers plus one employee**, opens **600
accounts**, records **1,800 transactions** (600 deposits, 600 fund transfers and
600 withdrawals), and submits **120 service requests**, processing 60 in FIFO order.
It verifies account balances, journal integrity and snapshot reload. It uses an
isolated temporary database and deletes it afterward. Timing includes registration
and login separately from the in-memory workload and snapshot I/O. These are
measured synthetic workloads, not production usage or a concurrency load test.

## Project structure

```text
BankManagementSystem/
├── include/bank/bank.hpp     # Banking domain types and service API
├── src/
│   ├── bank.cpp              # Data structures, auth, transactions, persistence
│   └── main.cpp              # Role-based terminal UI
├── tests/
│   ├── test_bank.cpp         # Automated service tests
│   └── smoke.sh              # End-to-end CLI and restart test
├── benchmarks/
│   └── workload.cpp          # Reproducible synthetic workload
├── .github/workflows/ci.yml  # Build and test automation on GitHub
├── CMakeLists.txt
├── Makefile
├── .gitignore
├── README.md
└── VERIFICATION.txt         # Actual local test and benchmark output
```

## Security and scope

Passwords use OpenSSL PBKDF2-HMAC-SHA256 (120,000 iterations), a random 128-bit
salt stored as hexadecimal, and a constant-time hash comparison. Unix terminals
hide password input; redirected input does not need terminal echo control.
Authorization is checked within the service methods, not just in menus.
The local snapshot is written with owner-only permissions on POSIX and replaced
using a same-directory temporary file and rename. Account balances are reconciled
against the recorded journal when loading.

This is a **local, single-process educational simulator**. It does not implement
concurrent access/locking, durable database transactions with fsync, tamper-proof
or cryptographically signed audit logs, encryption at rest, account recovery,
multi-employee enrollment, MFA or real-world payment processing. A local user
with database write access can modify it, including replacing the credentials.
The first-run employee setup assumes a trusted local operator. Do not run
multiple instances against the same database or use it as a real financial system.

## Interview talking points

1. **Why AVL rather than a plain BST?** Sequential IDs create a pathological
   `O(A)` unbalanced tree. AVL rotations maintain logarithmic height and lookup.
2. **Why both a journal and stacks?** One chronological ledger is the source of
   truth. Each stack holds indices into that ledger rather than duplicating entire
   transactions, allowing the recent-history view to follow LIFO order.
3. **How are transfers kept consistent?** Validate source ownership, both account
   statuses, available funds, destination capacity and distinct IDs first. Then
   book one transfer and adjust both balances in integer paise.
4. **Why a queue?** It preserves submission order and provides FIFO service
   request processing. The queue and stacks are reconstructed from saved records.
5. **How do you demonstrate scale?** Run the workload executable and report the
   synthetic dataset and actual test results, not fabricated production metrics.
6. **How would you scale further?** Introduce a transactional relational database,
   concurrent transaction integrity, access audit, robust authentication,
   rate limiting, and a production-quality security review.
