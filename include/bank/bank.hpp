#pragma once
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <queue>
#include <stack>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>
#include <utility>

namespace bank {
using Money = std::int64_t; // hundredths of one unit, not floating point
using Id = std::uint64_t;
inline constexpr Money MAX_MONEY = 9'000'000'000'000'000LL;
struct Error : std::runtime_error { using std::runtime_error::runtime_error; };
enum class Role { Customer, Employee };
enum class Status { Active, Frozen, Closed };
enum class TxKind { Deposit, Withdrawal, Transfer };
enum class RequestStatus { Pending, Approved, Rejected };

struct Account {
    Id id{};
    std::string owner;
    Money balance{};
    Status status{Status::Active};
};
struct Transaction {
    Id id{};
    TxKind kind{};
    Id from{}, to{};
    Money amount{};
    std::int64_t timestamp{};
};
struct Request {
    Id id{};
    std::string customer, description, response, employee;
    RequestStatus status{RequestStatus::Pending};
    std::int64_t timestamp{};
};
struct Stats {
    std::size_t users{}, customers{}, employees{}, accounts{}, transactions{}, requests{}, pending{}, tree_height{};
};

Money parse_money(const std::string& text);
std::string format_money(Money value);
std::string to_string(Role value);
std::string to_string(Status value);
std::string to_string(TxKind value);
std::string to_string(RequestStatus value);

// AVL tree: a self-balancing binary search tree keyed by account ID.
class AccountTree {
    struct Node {
        Account value;
        std::unique_ptr<Node> left, right;
        int height{1};
        explicit Node(Account a) : value(std::move(a)) {}
    };
    std::unique_ptr<Node> root_;
    std::size_t size_{};
    static int height(const std::unique_ptr<Node>& n);
    static void update(Node& n);
    static std::unique_ptr<Node> rotate_left(std::unique_ptr<Node> n);
    static std::unique_ptr<Node> rotate_right(std::unique_ptr<Node> n);
    static std::unique_ptr<Node> insert_node(std::unique_ptr<Node> n, Account a);
    static void inorder(const Node* n, std::vector<Account>& out);
public:
    void insert(Account a);
    Account* find(Id id);
    const Account* find(Id id) const;
    std::vector<Account> ordered() const;
    std::size_t size() const { return size_; }
    int height() const { return height(root_); }
};

class Bank;
class Session {
    const Bank* bank_;
    std::string username_;
    Role role_;
    Session(const Bank* bank, std::string username, Role role)
        : bank_(bank), username_(std::move(username)), role_(role) {}
    friend class Bank;
public:
    const std::string& username() const { return username_; }
    Role role() const { return role_; }
};

class Bank {
    struct User { Role role; std::string salt, password_hash; };
    std::unordered_map<std::string, User> users_;
    AccountTree accounts_;
    std::vector<Transaction> journal_;
    // Account ID -> LIFO stack of chronological ledger indices.
    std::unordered_map<Id, std::stack<std::size_t>> history_;
    std::vector<Request> requests_;
    // Request vector indices in submission order.
    std::queue<std::size_t> pending_;
    Id next_account_{100001}, next_tx_{1}, next_request_{1};

    void add_user(const std::string& username, const std::string& password, Role role);
    Role require_session(const Session& s) const;
    void require_role(const Session& s, Role role) const;
    Account& accessible(const Session& s, Id account_id);
    const Account& accessible(const Session& s, Id account_id) const;
    Account& active_owned(const Session& s, Id account_id);
    void record(Transaction tx);
public:
    bool has_employee() const;
    void bootstrap_employee(const std::string& username, const std::string& password);
    void register_customer(const std::string& username, const std::string& password);
    std::optional<Session> login(const std::string& username, const std::string& password) const;
    Id open_account(const Session& s, const std::string& customer = "");
    Account account(const Session& s, Id id) const;
    std::vector<Account> list_accounts(const Session& s) const;
    std::vector<std::string> list_customers(const Session& s) const;
    void deposit(const Session& s, Id id, Money amount);
    void withdraw(const Session& s, Id id, Money amount);
    void transfer(const Session& s, Id from, Id to, Money amount);
    std::vector<Transaction> history(const Session& s, Id id, std::size_t limit = 100) const;
    void set_status(const Session& s, Id id, Status status);
    Id submit_request(const Session& s, const std::string& description);
    std::vector<Request> list_requests(const Session& s) const;
    std::optional<Request> next_request(const Session& s) const;
    Request process_request(const Session& s, bool approve, const std::string& response);
    Stats stats(const Session& s) const;

    // A full, atomically replaced snapshot; local single-process simulator.
    void save(const std::filesystem::path& path) const;
    static Bank load(const std::filesystem::path& path);
};
} // namespace bank
