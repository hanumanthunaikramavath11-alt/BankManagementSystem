#include "bank/bank.hpp"
#include <chrono>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <random>
#include <vector>

using namespace bank;
using Clock=std::chrono::steady_clock;
double ms(Clock::time_point a,Clock::time_point b) {
    return std::chrono::duration<double,std::milli>(b-a).count();
}
int main() {
    namespace fs=std::filesystem;
    const auto temp=fs::temp_directory_path()/("bank-workload-"+std::to_string(Clock::now().time_since_epoch().count())+"-"+std::to_string(std::random_device{}())+".db");
    struct Cleanup {fs::path path;~Cleanup(){std::error_code ec;fs::remove(path,ec);}} cleanup{temp};
    try {
        constexpr std::size_t customers=120, per_customer=5;
        Bank b; const auto begin=Clock::now();
        b.bootstrap_employee("benchmark_staff","Synthetic-staff-123");
        auto staff=b.login("benchmark_staff","Synthetic-staff-123").value();
        std::vector<Session> sessions;std::vector<Id> accounts;
        for(std::size_t i=0;i<customers;++i) {
            auto name="customer_"+std::to_string(i);
            b.register_customer(name,"Synthetic-customer-123");
            sessions.push_back(b.login(name,"Synthetic-customer-123").value());
        }
        const auto auth_end=Clock::now();
        for(const auto& s:sessions)for(std::size_t j=0;j<per_customer;++j) accounts.push_back(b.open_account(s));
        for(std::size_t i=0;i<accounts.size();++i) b.deposit(sessions[i/per_customer],accounts[i],100000);
        for(std::size_t i=0;i<accounts.size();++i) b.transfer(sessions[i/per_customer],accounts[i],accounts[(i+1)%accounts.size()],500);
        for(std::size_t i=0;i<accounts.size();++i)b.withdraw(sessions[i/per_customer],accounts[i],1000);
        for(const auto& s:sessions)b.submit_request(s,"Synthetic request for benchmark");
        for(std::size_t i=0;i<customers/2;++i)b.process_request(staff,true,"Synthetic decision");
        const auto work_end=Clock::now();
        auto x=b.stats(staff);
        const Money expected=static_cast<Money>(accounts.size())*99000;
        Money total=0;for(const auto& a:b.list_accounts(staff))total+=a.balance;
        if(total!=expected||x.users!=121||x.accounts!=600||x.transactions!=1800||x.pending!=60||x.tree_height>12)
            throw Error("Benchmark invariant failed");
        auto sample=b.history(sessions.front(),accounts.front());
        if(sample.size()!=4||sample.front().kind!=TxKind::Withdrawal)throw Error("History check failed");
        b.save(temp);const auto saved=Clock::now();
        auto reloaded=Bank::load(temp);const auto loaded=Clock::now();
        auto new_staff=reloaded.login("benchmark_staff","Synthetic-staff-123").value();
        auto y=reloaded.stats(new_staff);
        Money restored=0;for(const auto& a:reloaded.list_accounts(new_staff))restored+=a.balance;
        if(restored!=expected||y.users!=x.users||y.accounts!=x.accounts||y.transactions!=x.transactions||y.pending!=x.pending)
            throw Error("Reload verification failed");
        std::cout<<"SYNTHETIC BANKING WORKLOAD (local simulation)\n"
            <<"Registered users: "<<x.users<<" ("<<x.customers<<" customers + "<<x.employees<<" employee)\n"
            <<"Accounts: "<<x.accounts<<"\nTransactions processed: "<<x.transactions<<" (600 deposits, 600 transfers, 600 withdrawals)\n"
            <<"Service requests: "<<x.requests<<" ("<<x.pending<<" pending)\nAVL BST height: "<<x.tree_height
            <<"\nFinal aggregate balance: INR "<<format_money(total)<<"\n"
            <<std::fixed<<std::setprecision(2)
            <<"Registration and authentication: "<<ms(begin,auth_end)<<" ms\n"
            <<"In-memory account/transaction/request workload: "<<ms(auth_end,work_end)<<" ms\n"
            <<"Snapshot save: "<<ms(work_end,saved)<<" ms (includes invariant checks)\n"
            <<"Snapshot reload: "<<ms(saved,loaded)<<" ms\n"
            <<"Snapshot bytes: "<<fs::file_size(temp)<<"\n"
            <<"Balance conservation, history and persistence: PASS\n";
        return 0;
    } catch(const std::exception& e){std::cerr<<"Benchmark failed: "<<e.what()<<'\n';return 1;}
}
