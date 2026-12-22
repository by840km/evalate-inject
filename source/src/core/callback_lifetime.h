#pragma once
#include <atomic>
namespace CallbackLifetime {
inline std::atomic<unsigned> active{0};
struct Lease {
 Lease(){active.fetch_add(1,std::memory_order_acq_rel);}
 ~Lease(){active.fetch_sub(1,std::memory_order_acq_rel);}
 Lease(const Lease&)=delete;
 Lease& operator=(const Lease&)=delete;
};
}
