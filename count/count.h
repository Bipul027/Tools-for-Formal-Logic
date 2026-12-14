#include "../wff/validator.h"
#include "../tseiten/tseitin.h"
#include <boost/multiprecision/cpp_int.hpp>

using boost::multiprecision::cpp_int;

struct Watcher
{
    int clause_index;
    int blocker;
};

namespace Countnamespace
{
    using Clause = std::vector<int>;
    using Clauses = std::vector<Clause>;
    using Model = std::vector<int>;
    using Level = std::vector<int>;
    using Reason = std::vector<int>;
    using Dstack = std::vector<int>;
    using Dstacklevel = std::vector<int>;
    using Watches = std::vector<std::vector<Watcher>>;

}

struct Result
{
    bool sat;
    uint64_t conflicts;
    uint64_t decisions;
    cpp_int satAssignments;
};

Result Count(const Formula &formula);
Result CountCNF(const CNF &F);