#include "bank/bank.hpp"
#include <charconv>
#include <ctime>
#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>
#if defined(__unix__) || defined(__APPLE__)
#include <termios.h>
#include <unistd.h>
#endif

using namespace bank;
namespace {
struct EndInput {};
std::string input(const std::string& prompt) {
    std::cout<<prompt<<std::flush;
    std::string s; if(!std::getline(std::cin,s)) throw EndInput{};
    // Support Windows CRLF when redirecting scripted input on Unix.
    if(!s.empty()&&s.back()=='\r') s.pop_back();
    return s;
}
std::string password(const std::string& prompt) {
#if defined(__unix__) || defined(__APPLE__)
    struct EchoGuard {
        termios old{}; bool hidden=false;
        EchoGuard() {
            if(isatty(STDIN_FILENO)&&tcgetattr(STDIN_FILENO,&old)==0) {
                auto t=old; t.c_lflag &= ~ECHO; hidden=tcsetattr(STDIN_FILENO,TCSAFLUSH,&t)==0;
            }
        }
        ~EchoGuard(){if(hidden){tcsetattr(STDIN_FILENO,TCSANOW,&old);std::cout<<'\n';}}
    } guard;
#endif
    return input(prompt);
}
Id number(const std::string& prompt) {
    auto s=input(prompt); Id result=0;
    auto parsed=std::from_chars(s.data(),s.data()+s.size(),result);
    if(parsed.ec!=std::errc{}||parsed.ptr!=s.data()+s.size()) throw Error("Enter a nonnegative whole number");
    return result;
}
std::string time_text(std::int64_t seconds) {
    std::time_t t=static_cast<std::time_t>(seconds); auto* utc=std::gmtime(&t);
    if(!utc) return std::to_string(seconds);
    std::ostringstream o; o<<std::put_time(utc,"%Y-%m-%d %H:%M UTC"); return o.str();
}
void print_account(const Account& a) {
    std::cout<<"#"<<a.id<<"  "<<a.owner<<"  INR "<<format_money(a.balance)<<"  "<<to_string(a.status)<<'\n';
}
void accounts(const Bank& b,const Session& s) {
    auto list=b.list_accounts(s);
    if(list.empty()) std::cout<<"No accounts.\n";
    for(const auto& a:list) print_account(a);
}
void statement(const Bank& b,const Session& s) {
    auto id=number("Account ID: ");
    auto history=b.history(s,id,100);
    if(history.empty()) std::cout<<"No transactions.\n";
    for(const auto& tx:history) {
        std::cout<<"#"<<tx.id<<"  "<<time_text(tx.timestamp)<<"  "<<to_string(tx.kind)<<"  "
                 <<(tx.to==id?"+":"-")<<"INR "<<format_money(tx.amount);
        if(tx.kind==TxKind::Transfer) std::cout<<"  "<<tx.from<<" -> "<<tx.to;
        std::cout<<'\n';
    }
}
void print_request(const Request& r) {
    std::cout<<"#"<<r.id<<"  "<<r.customer<<"  "<<to_string(r.status)<<"  "<<time_text(r.timestamp)
        <<"\n  "<<r.description<<'\n';
    if(r.status!=RequestStatus::Pending) std::cout<<"  "<<r.employee<<": "<<r.response<<'\n';
}
void requests(const Bank& b,const Session& s) {
    auto list=b.list_requests(s); if(list.empty()) std::cout<<"No service requests.\n";
    for(const auto& r:list) print_request(r);
}
// A failed disk commit is fatal, not an ordinary menu validation error.
void persist(const Bank& b,const std::filesystem::path& path) {
    try {b.save(path);} catch(const std::exception& e) {throw std::runtime_error(std::string("Save failed; exiting to avoid unsaved operations: ")+e.what());}
}
void customer_menu(Bank& b,const Session& s,const std::filesystem::path& path) {
    while(true) {
        std::cout<<"\nCUSTOMER | "<<s.username()<<"\n"
            <<"1. Open account\n2. List my accounts\n3. Check balance / status\n"
            <<"4. Deposit\n5. Withdraw\n6. Transfer funds\n7. Transaction statement\n"
            <<"8. Submit service request\n9. Track service requests\n0. Logout\n";
        try {
            switch(number("Choose: ")) {
                case 0:return;
                case 1:{auto id=b.open_account(s);persist(b,path);std::cout<<"Opened account #"<<id<<'\n';break;}
                case 2:accounts(b,s);break;
                case 3:print_account(b.account(s,number("Account ID: ")));break;
                case 4:{auto id=number("Account ID: ");auto amount=parse_money(input("Deposit (INR): "));
                    b.deposit(s,id,amount);persist(b,path);std::cout<<"Deposit successful.\n";break;}
                case 5:{auto id=number("Account ID: ");auto amount=parse_money(input("Withdrawal (INR): "));
                    b.withdraw(s,id,amount);persist(b,path);std::cout<<"Withdrawal successful.\n";break;}
                case 6:{auto from=number("Source account ID: ");auto to=number("Destination account ID: ");
                    auto amount=parse_money(input("Transfer (INR): "));b.transfer(s,from,to,amount);persist(b,path);
                    std::cout<<"Transfer successful.\n";break;}
                case 7:statement(b,s);break;
                case 8:{auto id=b.submit_request(s,input("Describe your request: "));persist(b,path);std::cout<<"Submitted request #"<<id<<'\n';break;}
                case 9:requests(b,s);break;
                default:std::cout<<"Invalid choice.\n";
            }
        } catch(const Error& e){std::cerr<<"Error: "<<e.what()<<'\n';}
    }
}
void employee_menu(Bank& b,const Session& s,const std::filesystem::path& path) {
    while(true) {
        std::cout<<"\nEMPLOYEE | "<<s.username()<<"\n"
            <<"1. List customers\n2. List all accounts\n3. Search account\n4. Open account for customer\n"
            <<"5. Freeze account\n6. Unfreeze account\n7. Close zero-balance account\n"
            <<"8. Account statement\n9. List service requests\n10. Process next FIFO request\n"
            <<"11. System statistics\n0. Logout\n";
        try {
            switch(number("Choose: ")) {
                case 0:return;
                case 1:{auto list=b.list_customers(s);if(list.empty())std::cout<<"No customers.\n";for(const auto& name:list)std::cout<<name<<'\n';break;}
                case 2:accounts(b,s);break;
                case 3:print_account(b.account(s,number("Account ID: ")));break;
                case 4:{auto id=b.open_account(s,input("Customer username: "));persist(b,path);std::cout<<"Opened account #"<<id<<'\n';break;}
                case 5:b.set_status(s,number("Account ID: "),Status::Frozen);persist(b,path);std::cout<<"Frozen.\n";break;
                case 6:b.set_status(s,number("Account ID: "),Status::Active);persist(b,path);std::cout<<"Unfrozen.\n";break;
                case 7:b.set_status(s,number("Account ID: "),Status::Closed);persist(b,path);std::cout<<"Closed.\n";break;
                case 8:statement(b,s);break;
                case 9:requests(b,s);break;
                case 10:{
                    auto next=b.next_request(s);if(!next){std::cout<<"No pending requests.\n";break;}
                    print_request(*next);auto decision=number("1=approve, 2=reject, 0=cancel: ");
                    if(decision==0)break;
                    if(decision!=1&&decision!=2)throw Error("Invalid decision");
                    auto r=b.process_request(s,decision==1,input("Response: "));persist(b,path);
                    std::cout<<"Request #"<<r.id<<" "<<to_string(r.status)<<".\n";break;}
                case 11:{auto x=b.stats(s);std::cout<<"Users: "<<x.users<<" ("<<x.customers<<" customers, "<<x.employees<<" employees)\nAccounts: "
                    <<x.accounts<<"\nTransactions: "<<x.transactions<<"\nRequests: "<<x.requests<<" ("<<x.pending<<" pending)\nAVL height: "<<x.tree_height<<'\n';break;}
                default:std::cout<<"Invalid choice.\n";
            }
        } catch(const Error& e){std::cerr<<"Error: "<<e.what()<<'\n';}
    }
}
}
int main(int argc,char** argv) {
    try {
        std::filesystem::path path="data/bank.db";
        if(argc==2&&std::string(argv[1])=="--help") {
            std::cout<<"Usage: bank_app [--data PATH]\nDefault: data/bank.db\n";return 0;
        }
        if(argc==3&&std::string(argv[1])=="--data")path=argv[2];
        else if(argc!=1) {std::cerr<<"Usage: bank_app [--data PATH]\n";return 2;}
        Bank b=std::filesystem::exists(path)?Bank::load(path):Bank{};
        std::cout<<"\nBANK MANAGEMENT SYSTEM\nEducational banking simulator (INR)\n";
        while(!b.has_employee()) {
            std::cout<<"First run: create the local employee administrator.\n";
            try {
                auto name=input("Employee username: ");auto pass=password("Employee password (8+ characters): ");
                b.bootstrap_employee(name,pass);persist(b,path);std::cout<<"Employee created.\n";
            } catch(const Error& e){std::cerr<<"Error: "<<e.what()<<'\n';}
        }
        while(true) {
            std::cout<<"\n1. Register customer\n2. Login\n0. Exit\n";
            try {
                switch(number("Choose: ")) {
                    case 0:std::cout<<"Goodbye.\n";return 0;
                    case 1:{auto name=input("Username: ");auto pass=password("Password (8+ characters): ");
                        b.register_customer(name,pass);persist(b,path);std::cout<<"Customer registered.\n";break;}
                    case 2:{auto name=input("Username: ");auto pass=password("Password: ");auto session=b.login(name,pass);
                        if(!session){std::cout<<"Invalid credentials.\n";break;}
                        if(session->role()==Role::Customer)customer_menu(b,*session,path);else employee_menu(b,*session,path);break;}
                    default:std::cout<<"Invalid choice.\n";
                }
            } catch(const Error& e){std::cerr<<"Error: "<<e.what()<<'\n';}
        }
    } catch(const EndInput&) {std::cout<<"\nInput closed.\n";return 0;}
    catch(const std::exception& e){std::cerr<<"Fatal: "<<e.what()<<'\n';return 1;}
}
