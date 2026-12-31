#include "bank/bank.hpp"
#include <algorithm>
#include <chrono>
#include <fstream>
#include <functional>
#include <iomanip>
#include <iostream>
#include <random>
#include <sstream>
#include <utility>

using namespace bank;
namespace {
void check(bool condition,const char* what) {if(!condition)throw std::runtime_error(what);}
template<class F> void rejects(F f) {
    try { f(); } catch(const Error&) { return; }
    throw std::runtime_error("Expected bank::Error");
}
struct Fixture {
    Bank b;
    Session employee, alice, bob;
    Id a{}, z{};
    static Session setup(Bank& bank) {
        bank.bootstrap_employee("staff","staff-pass-1");
        bank.register_customer("alice","alice-pass-1");
        bank.register_customer("bob","bob-pass-123");
        return bank.login("staff","staff-pass-1").value();
    }
    Fixture():employee(setup(b)),alice(b.login("alice","alice-pass-1").value()),bob(b.login("bob","bob-pass-123").value()) {
        a=b.open_account(alice); z=b.open_account(bob);
    }
};
struct TempDir {
    std::filesystem::path path;
    TempDir() {
        const auto stamp=std::chrono::steady_clock::now().time_since_epoch().count();
        path=std::filesystem::temp_directory_path()/("bank-tests-"+std::to_string(stamp)+"-"+std::to_string(std::random_device{}()));
        std::filesystem::create_directory(path);
    }
    ~TempDir(){std::error_code ec;std::filesystem::remove_all(path,ec);}
};
std::string file_text(const std::filesystem::path& path) {
    std::ifstream in(path);std::ostringstream out;out<<in.rdbuf();return out.str();
}
}
int main() {
    using Test=std::pair<const char*,std::function<void()>>;
    const std::vector<Test> tests{
        {"decimal parsing and formatting",[]{
            check(parse_money("125.50")==12550,"decimal");check(parse_money("1.2")==120,"fraction");
            check(parse_money("1")==100,"whole");check(format_money(5)=="0.05","format");
            check(parse_money("90000000000000")==MAX_MONEY,"limit");
        }},
        {"invalid decimal and overflow rejected",[]{
            for(auto s:{"","0","-1","1e3",".1","2.","1.234","100000000000000","1 2"})
                rejects([&]{parse_money(s);});
        }},
        {"AVL sorted insertion, lookup and height",[]{
            AccountTree tree;for(Id i=1;i<=1000;i++)tree.insert({i,"user",0,Status::Active});
            check(tree.size()==1000&&tree.height()<=12,"AVL height");
            auto ordered=tree.ordered();for(std::size_t i=0;i<ordered.size();i++)check(ordered[i].id==i+1,"in-order");
            check(tree.find(500)&&!tree.find(2000),"lookup");
        }},
        {"AVL rotations in mixed insertion order",[]{
            for(const std::vector<Id>& order: {std::vector<Id>{30,10,20}, {10,30,20}, {30,20,10}, {10,20,30}}){
                AccountTree tree;for(auto id:order)tree.insert({id,"user",0,Status::Active});
                check(tree.height()==2&&tree.ordered()[1].id==20,"rotation");
                rejects([&]{tree.insert({20,"user",0,Status::Active});});
                check(tree.size()==3&&tree.find(30),"duplicate changed tree");
            }
        }},
        {"registration and role authentication",[]{
            Fixture f;check(f.alice.role()==Role::Customer&&f.employee.role()==Role::Employee,"roles");
            check(!f.b.login("alice","bad-password")&&!f.b.login("missing","alice-pass-1"),"invalid login");
        }},
        {"registration validation",[]{
            Fixture f;rejects([&]{f.b.register_customer("alice","new-pass-1");});
            rejects([&]{f.b.register_customer("ab","new-pass-1");});
            rejects([&]{f.b.register_customer("charlie","short");});
            rejects([&]{f.b.bootstrap_employee("another","second-pass");});
        }},
        {"customer account ownership",[]{
            Fixture f;rejects([&]{f.b.account(f.alice,f.z);});rejects([&]{f.b.open_account(f.alice,"bob");});
            check(f.b.list_accounts(f.alice).size()==1&&f.b.list_accounts(f.employee).size()==2,"account visibility");
        }},
        {"employee provisioning and lookup",[]{
            Fixture f;auto id=f.b.open_account(f.employee,"alice");
            check(f.b.account(f.employee,id).owner=="alice","owner");
            check(f.b.list_customers(f.employee)==std::vector<std::string>{"alice","bob"},"customers");
            rejects([&]{f.b.open_account(f.employee,"missing");});rejects([&]{f.b.open_account(f.employee,"staff");});
        }},
        {"role separation",[]{
            Fixture f;rejects([&]{f.b.list_customers(f.alice);});rejects([&]{f.b.stats(f.bob);});
            rejects([&]{f.b.set_status(f.alice,f.a,Status::Frozen);});
            rejects([&]{f.b.deposit(f.employee,f.a,100);});
            rejects([&]{f.b.submit_request(f.employee,"request");});
            rejects([&]{f.b.next_request(f.alice);});
        }},
        {"foreign bank session rejected",[]{
            Fixture f;Bank other;other.register_customer("alice","alice-pass-1");
            rejects([&]{other.open_account(f.alice);});
        }},
        {"deposit and withdrawal exact balances",[]{
            Fixture f;f.b.deposit(f.alice,f.a,12345);f.b.withdraw(f.alice,f.a,345);
            check(f.b.account(f.alice,f.a).balance==12000,"balance");
        }},
        {"nonpositive and over-limit transactions",[]{
            Fixture f;rejects([&]{f.b.deposit(f.alice,f.a,0);});rejects([&]{f.b.withdraw(f.alice,f.a,-1);});
            rejects([&]{f.b.deposit(f.alice,f.a,MAX_MONEY+1);});
            check(f.b.stats(f.employee).transactions==0,"failed transactions recorded");
        }},
        {"insufficient funds leave state unchanged",[]{
            Fixture f;f.b.deposit(f.alice,f.a,1000);rejects([&]{f.b.withdraw(f.alice,f.a,1001);});
            rejects([&]{f.b.transfer(f.alice,f.a,f.z,1001);});
            check(f.b.account(f.alice,f.a).balance==1000&&f.b.account(f.bob,f.z).balance==0,"unchanged balance");
            check(f.b.stats(f.employee).transactions==1,"unchanged ledger");
        }},
        {"fund transfer conserves value and has one ledger record",[]{
            Fixture f;f.b.deposit(f.alice,f.a,10000);f.b.transfer(f.alice,f.a,f.z,2500);
            check(f.b.account(f.alice,f.a).balance==7500&&f.b.account(f.bob,f.z).balance==2500,"transfer balances");
            auto a=f.b.history(f.alice,f.a);auto z=f.b.history(f.bob,f.z);
            check(a.front().id==z.front().id&&f.b.stats(f.employee).transactions==2,"transfer journal");
        }},
        {"invalid destinations, self-transfer, foreign origin",[]{
            Fixture f;f.b.deposit(f.alice,f.a,1000);
            rejects([&]{f.b.transfer(f.alice,f.a,f.a,100);});rejects([&]{f.b.transfer(f.alice,f.a,999999,100);});
            rejects([&]{f.b.transfer(f.bob,f.a,f.z,100);});rejects([&]{f.b.deposit(f.bob,f.a,100);});
        }},
        {"balance overflow rejected for deposits and transfers",[]{
            Fixture f;f.b.deposit(f.bob,f.z,MAX_MONEY);f.b.deposit(f.alice,f.a,100);
            rejects([&]{f.b.deposit(f.bob,f.z,1);});rejects([&]{f.b.transfer(f.alice,f.a,f.z,1);});
            check(f.b.account(f.bob,f.z).balance==MAX_MONEY&&f.b.account(f.alice,f.a).balance==100,"overflow state");
        }},
        {"LIFO transaction history and limit",[]{
            Fixture f;f.b.deposit(f.alice,f.a,100);f.b.deposit(f.alice,f.a,200);f.b.withdraw(f.alice,f.a,50);
            auto h=f.b.history(f.alice,f.a,2);check(h.size()==2&&h[0].kind==TxKind::Withdrawal&&h[1].amount==200,"history order");
            check(f.b.history(f.alice,f.a,0).empty(),"zero limit");
            rejects([&]{f.b.history(f.bob,f.a);});
        }},
        {"freeze and unfreeze",[]{
            Fixture f;f.b.deposit(f.alice,f.a,1000);f.b.set_status(f.employee,f.a,Status::Frozen);
            rejects([&]{f.b.withdraw(f.alice,f.a,100);});rejects([&]{f.b.deposit(f.alice,f.a,100);});
            rejects([&]{f.b.transfer(f.alice,f.a,f.z,100);});
            f.b.set_status(f.employee,f.a,Status::Active);f.b.withdraw(f.alice,f.a,100);
            check(f.b.account(f.alice,f.a).balance==900,"unfreeze");
        }},
        {"frozen destination rejects incoming transfers",[]{
            Fixture f;f.b.deposit(f.alice,f.a,1000);f.b.set_status(f.employee,f.z,Status::Frozen);
            rejects([&]{f.b.transfer(f.alice,f.a,f.z,100);});check(f.b.account(f.alice,f.a).balance==1000,"unchanged");
        }},
        {"close only zero-balance accounts; irreversible",[]{
            Fixture f;f.b.deposit(f.alice,f.a,100);
            rejects([&]{f.b.set_status(f.employee,f.a,Status::Closed);});
            f.b.set_status(f.employee,f.z,Status::Closed);
            rejects([&]{f.b.set_status(f.employee,f.z,Status::Active);});
            rejects([&]{f.b.transfer(f.alice,f.a,f.z,10);});rejects([&]{f.b.deposit(f.bob,f.z,10);});
            check(f.b.account(f.bob,f.z).status==Status::Closed,"closed");
        }},
        {"FIFO requests and customer privacy",[]{
            Fixture f;auto first=f.b.submit_request(f.alice,"Update address");auto second=f.b.submit_request(f.bob,"Need statement");
            check(f.b.next_request(f.employee)->id==first,"FIFO peek");
            check(f.b.list_requests(f.alice).size()==1,"request privacy");
            auto a=f.b.process_request(f.employee,true,"Completed");
            auto z=f.b.process_request(f.employee,false,"Please clarify");
            check(a.id==first&&z.id==second&&z.status==RequestStatus::Rejected,"FIFO decisions");
            check(!f.b.next_request(f.employee),"queue empty");
        }},
        {"invalid requests do not consume queue",[]{
            Fixture f;rejects([&]{f.b.submit_request(f.alice," ");});rejects([&]{f.b.process_request(f.employee,true,"ok");});
            auto id=f.b.submit_request(f.alice,"Query");rejects([&]{f.b.process_request(f.employee,true,"");});
            check(f.b.next_request(f.employee)->id==id,"queue retained");
        }},
        {"snapshot round trip, history and queue reconstruction",[]{
            Fixture f;TempDir t;auto path=t.path/"bank.db";
            f.b.deposit(f.alice,f.a,1500);f.b.transfer(f.alice,f.a,f.z,500);
            f.b.submit_request(f.alice,"First");auto second=f.b.submit_request(f.bob,"Second");
            f.b.process_request(f.employee,true,"Done");f.b.set_status(f.employee,f.z,Status::Frozen);f.b.save(path);
            auto loaded=Bank::load(path);auto staff=loaded.login("staff","staff-pass-1").value();auto alice=loaded.login("alice","alice-pass-1").value();
            check(loaded.account(alice,f.a).balance==1000,"restored balance");
            check(loaded.account(staff,f.z).status==Status::Frozen,"restored status");
            check(loaded.history(alice,f.a).size()==2,"restored history");
            check(loaded.next_request(staff)->id==second,"restored queue");
            auto id=loaded.open_account(alice);check(id>f.z,"restored next ID");
            loaded.deposit(alice,id,25);loaded.save(path);
            auto again=Bank::load(path);check(again.stats(again.login("staff","staff-pass-1").value()).transactions==3,"second save");
        }},
        {"snapshot contains salted hashes, not password strings",[]{
            TempDir t;Bank b;b.bootstrap_employee("staff","same-pass-123");b.register_customer("alice","same-pass-123");
            auto path=t.path/"bank.db";b.save(path);auto text=file_text(path);check(text.find("same-pass-123")==std::string::npos,"plaintext password");
            std::ifstream in(path);std::string key,name,salt1,digest1,salt2,digest2;std::size_t count;int role;
            in>>key>>key>>count>>std::quoted(name)>>role>>std::quoted(salt1)>>std::quoted(digest1)
                >>std::quoted(name)>>role>>std::quoted(salt2)>>std::quoted(digest2);
            check(salt1.size()==32&&salt2.size()==32&&salt1!=salt2&&digest1!=digest2,"salt uniqueness");
        }},
        {"tampered balance rejected",[]{
            Fixture f;TempDir t;auto path=t.path/"bank.db";f.b.deposit(f.alice,f.a,1000);f.b.save(path);
            auto text=file_text(path);auto pos=text.find("100001 \"alice\" 1000 0");check(pos!=std::string::npos,"fixture");
            text.replace(pos,std::string("100001 \"alice\" 1000 0").size(),"100001 \"alice\" 1001 0");
            {std::ofstream out(path);out<<text;}rejects([&]{Bank::load(path);});
        }},
        {"truncated snapshot rejected",[]{
            TempDir t;auto path=t.path/"bad.db";{std::ofstream out(path);out<<"BANK_V1\nUSERS 1\n";}
            rejects([&]{Bank::load(path);});
        }},
        {"statistics reflect real workload",[]{
            Fixture f;f.b.deposit(f.alice,f.a,100);f.b.submit_request(f.bob,"Help");auto s=f.b.stats(f.employee);
            check(s.users==3&&s.customers==2&&s.employees==1&&s.accounts==2&&s.transactions==1&&s.requests==1&&s.pending==1,"stats");
        }}
    };
    std::size_t passed=0;
    for(const auto& test:tests) {
        try {test.second();++passed;std::cout<<"[PASS] "<<test.first<<'\n';}
        catch(const std::exception& e){std::cerr<<"[FAIL] "<<test.first<<": "<<e.what()<<'\n';}
    }
    std::cout<<passed<<'/'<<tests.size()<<" tests passed\n";return passed==tests.size()?0:1;
}
