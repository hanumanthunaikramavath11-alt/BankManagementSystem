#include "bank/bank.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <fstream>
#include <iomanip>
#include <limits>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <sstream>

namespace bank {
namespace {
constexpr int KDF_ROUNDS = 120000;
std::string hex(const unsigned char* p, std::size_t n) {
    static const char* digits = "0123456789abcdef";
    std::string out; out.reserve(2*n);
    for (std::size_t i=0; i<n; ++i) { out += digits[p[i] >> 4]; out += digits[p[i] & 15]; }
    return out;
}
bool is_hex(const std::string& s, std::size_t n) {
    return s.size()==n && std::all_of(s.begin(),s.end(),[](char c){return (c>='0'&&c<='9')||(c>='a'&&c<='f');});
}
std::string random_salt() {
    std::array<unsigned char, 16> salt{};
    if (RAND_bytes(salt.data(), static_cast<int>(salt.size())) != 1) throw Error("Random number generation failed");
    return hex(salt.data(), salt.size());
}
std::string password_hash(const std::string& password, const std::string& salt) {
    std::array<unsigned char, 32> digest{};
    if (PKCS5_PBKDF2_HMAC(password.data(), static_cast<int>(password.size()),
            reinterpret_cast<const unsigned char*>(salt.data()), static_cast<int>(salt.size()),
            KDF_ROUNDS, EVP_sha256(), static_cast<int>(digest.size()), digest.data()) != 1)
        throw Error("Password hashing failed");
    return hex(digest.data(),digest.size());
}
bool valid_username(const std::string& s) {
    return s.size()>=3 && s.size()<=40 && std::all_of(s.begin(),s.end(),[](unsigned char c){
        return (c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_'||c=='-';
    });
}
bool valid_text(const std::string& s, std::size_t max) {
    return !s.empty() && s.size()<=max && std::all_of(s.begin(),s.end(),[](unsigned char c){return c>=32 && c!=127;})
        && s.find_first_not_of(' ')!=std::string::npos;
}
void check_amount(Money n) { if(n<=0 || n>MAX_MONEY) throw Error("Amount must be positive and within the permitted range"); }
void check_credit(Money balance, Money amount) { if(balance>MAX_MONEY-amount) throw Error("Balance limit exceeded"); }
std::int64_t timestamp() {
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}
void require(bool condition, const char* message) { if(!condition) throw Error(message); }
template<class Enum> Enum read_enum(int n, int max) {
    require(n>=0 && n<=max, "Invalid enum in snapshot"); return static_cast<Enum>(n);
}
void section(std::istream& in, const char* expected, std::size_t& count) {
    std::string key; require(static_cast<bool>(in >> key >> count) && key==expected && count<=2000000, "Invalid snapshot section");
}
}

Money parse_money(const std::string& text) {
    if(text.empty()) throw Error("Enter a positive decimal amount, e.g. 125.50");
    Money whole=0, fraction=0; unsigned decimals=0; bool dot=false, integer=false;
    for(char c:text) {
        if(c=='.'&&!dot&&integer) {dot=true; continue;}
        if(c<'0'||c>'9') throw Error("Invalid decimal amount");
        int digit=c-'0';
        if(!dot) {
            integer=true;
            if(whole>(MAX_MONEY/100-digit)/10) throw Error("Amount exceeds limit");
            whole=whole*10+digit;
        } else {
            if(++decimals>2) throw Error("Use at most two decimal places");
            fraction=fraction*10+digit;
        }
    }
    if(!integer||(dot&&!decimals)) throw Error("Invalid decimal amount");
    if(decimals==1) fraction*=10;
    Money result=whole*100+fraction;
    check_amount(result); return result;
}
std::string format_money(Money value) {
    std::ostringstream out; out<<value/100<<'.'<<std::setw(2)<<std::setfill('0')<<value%100; return out.str();
}
std::string to_string(Role v) { return v==Role::Customer?"Customer":"Employee"; }
std::string to_string(Status v) { switch(v){case Status::Active:return "Active";case Status::Frozen:return "Frozen";case Status::Closed:return "Closed";} return "?"; }
std::string to_string(TxKind v) { switch(v){case TxKind::Deposit:return "Deposit";case TxKind::Withdrawal:return "Withdrawal";case TxKind::Transfer:return "Transfer";} return "?"; }
std::string to_string(RequestStatus v) { switch(v){case RequestStatus::Pending:return "Pending";case RequestStatus::Approved:return "Approved";case RequestStatus::Rejected:return "Rejected";} return "?"; }

int AccountTree::height(const std::unique_ptr<Node>& n) { return n?n->height:0; }
void AccountTree::update(Node& n) { n.height=1+std::max(height(n.left),height(n.right)); }
std::unique_ptr<AccountTree::Node> AccountTree::rotate_left(std::unique_ptr<Node> n) {
    auto r=std::move(n->right); n->right=std::move(r->left); update(*n); r->left=std::move(n); update(*r); return r;
}
std::unique_ptr<AccountTree::Node> AccountTree::rotate_right(std::unique_ptr<Node> n) {
    auto l=std::move(n->left); n->left=std::move(l->right); update(*n); l->right=std::move(n); update(*l); return l;
}
std::unique_ptr<AccountTree::Node> AccountTree::insert_node(std::unique_ptr<Node> n, Account a) {
    if(!n) return std::make_unique<Node>(std::move(a));
    const auto id=a.id;
    if(id<n->value.id) n->left=insert_node(std::move(n->left),std::move(a));
    else n->right=insert_node(std::move(n->right),std::move(a));
    update(*n);
    int balance=height(n->left)-height(n->right);
    if(balance>1) {
        if(id>n->left->value.id) n->left=rotate_left(std::move(n->left));
        return rotate_right(std::move(n));
    }
    if(balance< -1) {
        if(id<n->right->value.id) n->right=rotate_right(std::move(n->right));
        return rotate_left(std::move(n));
    }
    return n;
}
void AccountTree::insert(Account a) {
    if(find(a.id)) throw Error("Duplicate account ID");
    root_=insert_node(std::move(root_),std::move(a)); ++size_;
}
Account* AccountTree::find(Id id) {
    return const_cast<Account*>(static_cast<const AccountTree&>(*this).find(id));
}
const Account* AccountTree::find(Id id) const {
    const Node* node=root_.get();
    while(node) {
        if(id==node->value.id) return &node->value;
        node=(id<node->value.id)?node->left.get():node->right.get();
    }
    return nullptr;
}
void AccountTree::inorder(const Node* n, std::vector<Account>& out) {
    if(n){inorder(n->left.get(),out);out.push_back(n->value);inorder(n->right.get(),out);}
}
std::vector<Account> AccountTree::ordered() const {
    std::vector<Account> out; out.reserve(size_); inorder(root_.get(),out); return out;
}

bool Bank::has_employee() const {
    return std::any_of(users_.begin(),users_.end(),[](const auto& p){return p.second.role==Role::Employee;});
}
void Bank::add_user(const std::string& username,const std::string& password,Role role) {
    require(valid_username(username),"Username must be 3-40 letters, digits, underscores or hyphens");
    require(password.size()>=8&&password.size()<=128,"Password must have 8-128 characters");
    require(!users_.count(username),"Username already registered");
    auto salt=random_salt(); auto digest=password_hash(password,salt);
    users_.emplace(username,User{role,std::move(salt),std::move(digest)});
}
void Bank::bootstrap_employee(const std::string& username,const std::string& password) {
    require(!has_employee(),"Employee already initialized");
    add_user(username,password,Role::Employee);
}
void Bank::register_customer(const std::string& username,const std::string& password) { add_user(username,password,Role::Customer); }
std::optional<Session> Bank::login(const std::string& username,const std::string& password) const {
    if(password.size()>128) return std::nullopt;
    auto it=users_.find(username);
    // Hash even for unknown users to reduce simple username timing differences.
    const std::string dummy(32,'0');
    auto digest=password_hash(password,it==users_.end()?dummy:it->second.salt);
    if(it==users_.end()||CRYPTO_memcmp(digest.data(),it->second.password_hash.data(),digest.size())!=0) return std::nullopt;
    return Session(this,username,it->second.role);
}
Role Bank::require_session(const Session& s) const {
    require(s.bank_==this,"Invalid session");
    auto it=users_.find(s.username_);
    require(it!=users_.end()&&it->second.role==s.role_,"Invalid session");
    return it->second.role;
}
void Bank::require_role(const Session& s,Role role) const { require(require_session(s)==role,"Access denied for this role"); }
const Account& Bank::accessible(const Session& s,Id id) const {
    auto role=require_session(s);
    const auto* a=accounts_.find(id);
    require(a!=nullptr,"Account not found");
    require(role==Role::Employee||a->owner==s.username_,"Access denied for this account");
    return *a;
}
Account& Bank::accessible(const Session& s,Id id) { return const_cast<Account&>(static_cast<const Bank&>(*this).accessible(s,id)); }
Account& Bank::active_owned(const Session& s,Id id) {
    require_role(s,Role::Customer); auto& a=accessible(s,id);
    require(a.status==Status::Active,"Account is not active"); return a;
}
Id Bank::open_account(const Session& s,const std::string& customer) {
    auto role=require_session(s);
    auto owner=customer.empty()?s.username_:customer;
    require(role==Role::Employee||owner==s.username_,"Customers may only open their own accounts");
    auto it=users_.find(owner); require(it!=users_.end()&&it->second.role==Role::Customer,"Customer not found");
    require(next_account_<std::numeric_limits<Id>::max(),"Account ID limit reached");
    auto id=next_account_; accounts_.insert({id,owner,0,Status::Active}); ++next_account_; return id;
}
Account Bank::account(const Session& s,Id id) const {return accessible(s,id);}
std::vector<Account> Bank::list_accounts(const Session& s) const {
    auto role=require_session(s); auto out=accounts_.ordered();
    if(role==Role::Customer) out.erase(std::remove_if(out.begin(),out.end(),[&](const Account& a){return a.owner!=s.username_;}),out.end());
    return out;
}
std::vector<std::string> Bank::list_customers(const Session& s) const {
    require_role(s,Role::Employee); std::vector<std::string> out;
    for(const auto& p:users_) if(p.second.role==Role::Customer) out.push_back(p.first);
    std::sort(out.begin(),out.end()); return out;
}
void Bank::record(Transaction tx) {
    require(next_tx_<std::numeric_limits<Id>::max(),"Transaction ID limit reached");
    tx.id=next_tx_; const auto index=journal_.size(); journal_.push_back(tx);
    if(tx.from) history_[tx.from].push(index);
    if(tx.to) history_[tx.to].push(index);
    ++next_tx_;
}
void Bank::deposit(const Session& s,Id id,Money amount) {
    check_amount(amount); auto& a=active_owned(s,id); check_credit(a.balance,amount);
    record({0,TxKind::Deposit,0,id,amount,timestamp()}); a.balance+=amount;
}
void Bank::withdraw(const Session& s,Id id,Money amount) {
    check_amount(amount); auto& a=active_owned(s,id); require(a.balance>=amount,"Insufficient funds");
    record({0,TxKind::Withdrawal,id,0,amount,timestamp()}); a.balance-=amount;
}
void Bank::transfer(const Session& s,Id from,Id to,Money amount) {
    check_amount(amount); require(from!=to,"Source and destination must differ"); auto& src=active_owned(s,from);
    auto* dest=accounts_.find(to); require(dest&&dest->status==Status::Active,"Destination account unavailable");
    require(src.balance>=amount,"Insufficient funds"); check_credit(dest->balance,amount);
    record({0,TxKind::Transfer,from,to,amount,timestamp()}); src.balance-=amount; dest->balance+=amount;
}
std::vector<Transaction> Bank::history(const Session& s,Id id,std::size_t limit) const {
    accessible(s,id); std::vector<Transaction> out;
    auto it=history_.find(id); if(it==history_.end()) return out;
    auto stack=it->second; out.reserve(std::min(limit,stack.size()));
    while(!stack.empty()&&out.size()<limit){out.push_back(journal_.at(stack.top()));stack.pop();}
    return out;
}
void Bank::set_status(const Session& s,Id id,Status status) {
    require_role(s,Role::Employee); auto& a=accessible(s,id);
    require(status==Status::Active||status==Status::Frozen||status==Status::Closed,"Invalid account status");
    require(a.status!=Status::Closed,"Closed accounts cannot be reopened");
    require(status!=Status::Closed||a.balance==0,"Account must have zero balance before closure"); a.status=status;
}
Id Bank::submit_request(const Session& s,const std::string& description) {
    require_role(s,Role::Customer); require(valid_text(description,500),"Request must contain 1-500 printable characters");
    require(next_request_<std::numeric_limits<Id>::max(),"Request ID limit reached");
    auto id=next_request_; requests_.push_back({id,s.username_,description,"","",RequestStatus::Pending,timestamp()});
    pending_.push(requests_.size()-1); ++next_request_; return id;
}
std::vector<Request> Bank::list_requests(const Session& s) const {
    auto role=require_session(s); std::vector<Request> out;
    for(const auto& r:requests_) if(role==Role::Employee||r.customer==s.username_) out.push_back(r);
    return out;
}
std::optional<Request> Bank::next_request(const Session& s) const {
    require_role(s,Role::Employee); if(pending_.empty()) return std::nullopt; return requests_.at(pending_.front());
}
Request Bank::process_request(const Session& s,bool approve,const std::string& response) {
    require_role(s,Role::Employee); require(!pending_.empty(),"No pending requests");
    require(valid_text(response,500),"Response must contain 1-500 printable characters");
    auto& r=requests_.at(pending_.front()); r.response=response; r.employee=s.username_;
    r.status=approve?RequestStatus::Approved:RequestStatus::Rejected; pending_.pop(); return r;
}
Stats Bank::stats(const Session& s) const {
    require_role(s,Role::Employee); Stats out;
    out.users=users_.size(); out.employees=std::count_if(users_.begin(),users_.end(),[](const auto& p){return p.second.role==Role::Employee;});
    out.customers=out.users-out.employees; out.accounts=accounts_.size();out.transactions=journal_.size();
    out.requests=requests_.size();out.pending=pending_.size();out.tree_height=static_cast<std::size_t>(accounts_.height());return out;
}

void Bank::save(const std::filesystem::path& path) const {
    namespace fs=std::filesystem;
    if(path.has_parent_path()) fs::create_directories(path.parent_path());
    auto tmp=path; tmp += ".tmp";
    try {
        std::ofstream out(tmp,std::ios::trunc);
        require(static_cast<bool>(out),"Cannot open temporary snapshot");
        fs::permissions(tmp,fs::perms::owner_read|fs::perms::owner_write,fs::perm_options::replace);
        out<<"BANK_V1\nUSERS "<<users_.size()<<'\n';
        std::vector<std::string> names; for(const auto& p:users_) names.push_back(p.first);
        std::sort(names.begin(),names.end());
        for(const auto& name:names) {
            const auto& u=users_.at(name);
            out<<std::quoted(name)<<' '<<static_cast<int>(u.role)<<' '<<std::quoted(u.salt)<<' '<<std::quoted(u.password_hash)<<'\n';
        }
        out<<"ACCOUNTS "<<accounts_.size()<<'\n';
        for(const auto& a:accounts_.ordered()) out<<a.id<<' '<<std::quoted(a.owner)<<' '<<a.balance<<' '<<static_cast<int>(a.status)<<'\n';
        out<<"TRANSACTIONS "<<journal_.size()<<'\n';
        for(const auto& tx:journal_) out<<tx.id<<' '<<static_cast<int>(tx.kind)<<' '<<tx.from<<' '<<tx.to<<' '<<tx.amount<<' '<<tx.timestamp<<'\n';
        out<<"REQUESTS "<<requests_.size()<<'\n';
        for(const auto& r:requests_) out<<r.id<<' '<<std::quoted(r.customer)<<' '<<std::quoted(r.description)<<' '
            <<std::quoted(r.response)<<' '<<std::quoted(r.employee)<<' '<<static_cast<int>(r.status)<<' '<<r.timestamp<<'\n';
        out<<"END\n"; out.flush(); require(static_cast<bool>(out),"Snapshot write failed");
        out.close(); require(static_cast<bool>(out),"Snapshot close failed");
        fs::rename(tmp,path);
    } catch(...) {
        std::error_code ec; fs::remove(tmp,ec); throw;
    }
}
Bank Bank::load(const std::filesystem::path& path) {
    std::ifstream in(path); require(static_cast<bool>(in),"Cannot open snapshot");
    std::string key; require(static_cast<bool>(in>>key)&&key=="BANK_V1","Invalid snapshot format");
    Bank b; std::size_t count=0;
    section(in,"USERS",count);
    for(std::size_t i=0;i<count;++i) {
        std::string name,salt,digest; int role;
        require(static_cast<bool>(in>>std::quoted(name)>>role>>std::quoted(salt)>>std::quoted(digest)),"Invalid user record");
        require(valid_username(name)&&is_hex(salt,32)&&is_hex(digest,64),"Invalid user data");
        require(b.users_.emplace(name,User{read_enum<Role>(role,1),salt,digest}).second,"Duplicate user record");
    }
    section(in,"ACCOUNTS",count);
    std::unordered_map<Id,Money> expected;
    for(std::size_t i=0;i<count;++i) {
        Account a; int status;
        require(static_cast<bool>(in>>a.id>>std::quoted(a.owner)>>a.balance>>status),"Invalid account record");
        a.status=read_enum<Status>(status,2);
        auto user=b.users_.find(a.owner);
        require(a.id>=100001&&a.id<std::numeric_limits<Id>::max()&&a.balance>=0&&a.balance<=MAX_MONEY
            &&user!=b.users_.end()&&user->second.role==Role::Customer,"Invalid account data");
        require(a.status!=Status::Closed||a.balance==0,"Closed account has nonzero balance");
        require(expected.emplace(a.id,a.balance).second,"Duplicate account record");
        b.next_account_=std::max(b.next_account_,a.id+1);
        a.balance=0; b.accounts_.insert(std::move(a));
    }
    section(in,"TRANSACTIONS",count);
    for(std::size_t i=0;i<count;++i) {
        Transaction tx; int kind;
        require(static_cast<bool>(in>>tx.id>>kind>>tx.from>>tx.to>>tx.amount>>tx.timestamp),"Invalid transaction record");
        tx.kind=read_enum<TxKind>(kind,2);
        require(tx.id==b.next_tx_&&tx.timestamp>0,"Invalid transaction sequence");
        check_amount(tx.amount);
        auto* from=b.accounts_.find(tx.from); auto* to=b.accounts_.find(tx.to);
        switch(tx.kind) {
            case TxKind::Deposit: require(tx.from==0&&to,"Invalid deposit endpoints"); break;
            case TxKind::Withdrawal: require(from&&tx.to==0,"Invalid withdrawal endpoints"); break;
            case TxKind::Transfer: require(from&&to&&tx.from!=tx.to,"Invalid transfer endpoints"); break;
        }
        if(from) require(from->balance>=tx.amount,"Ledger contains overdraft");
        if(to) check_credit(to->balance,tx.amount);
        b.record(tx); if(from) from->balance-=tx.amount; if(to) to->balance+=tx.amount;
    }
    for(const auto& p:expected) require(b.accounts_.find(p.first)->balance==p.second,"Ledger does not reconcile with account balance");
    section(in,"REQUESTS",count);
    bool seen_pending=false;
    for(std::size_t i=0;i<count;++i) {
        Request r; int status;
        require(static_cast<bool>(in>>r.id>>std::quoted(r.customer)>>std::quoted(r.description)>>std::quoted(r.response)
            >>std::quoted(r.employee)>>status>>r.timestamp),"Invalid request record");
        r.status=read_enum<RequestStatus>(status,2);
        auto customer=b.users_.find(r.customer);
        require(r.id==b.next_request_&&r.timestamp>0&&customer!=b.users_.end()&&customer->second.role==Role::Customer
            &&valid_text(r.description,500),"Invalid request data");
        if(r.status==RequestStatus::Pending) {
            require(r.employee.empty()&&r.response.empty(),"Pending request has a decision");
            seen_pending=true; b.pending_.push(b.requests_.size());
        } else {
            auto employee=b.users_.find(r.employee);
            require(!seen_pending&&employee!=b.users_.end()&&employee->second.role==Role::Employee&&valid_text(r.response,500),"Invalid request decision or FIFO order");
        }
        b.requests_.push_back(std::move(r)); ++b.next_request_;
    }
    require(static_cast<bool>(in>>key)&&key=="END","Incomplete snapshot");
    require(!(in>>key)&&in.eof(),"Unexpected snapshot data");
    return b;
}
} // namespace bank
