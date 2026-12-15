#include "../wff/validator.h"
#include "../tseiten/tseitin.h"
#include <boost/multiprecision/cpp_int.hpp>

using boost::multiprecision::cpp_int;

enum Assignment
{
    UNASSIGNED = -1,
    FALSE = 0,
    TRUE = 1
};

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

struct Component
{
    // sorted by magnitude of the values
    std::vector<int> prop;
    std::vector<int> clause_indices;
};

struct Result
{
    bool sat;
    uint64_t conflicts;
    uint64_t decisions;
    cpp_int satAssignments;
};
using namespace Countnamespace;
struct ModelCounter
{
    Clauses &clauses;
    int propNums;

    Watches watches;
    std::vector<int8_t> val;
    Dstack dstack;
    Dstacklevel dstacklevel;
    std::vector<size_t> head_stack;
    std::vector<uint8_t> flipped;

    std::vector<std::vector<int>> occurences;
    // the lastcall number at which a variable is visited
    std::vector<int> varLastVisit;
    // The component number to which a variable is present in
    std::vector<int> varComponent;
    std::vector<int> clauseLastVisit;
    std::vector<int> clauseComponent;
    // number of calls of splitComponent
    int32_t lastCall = 0;

    std::vector<int> score;

    size_t prop_head = 0;
    size_t unsat_head = 0;
    int dlevel = 0;

    uint64_t conflicts = 0;
    uint64_t decisions = 0;
    cpp_int satAssignments = 0;

    ModelCounter(Clauses &clauses_ref, int num_vars)
        : clauses(clauses_ref),
          propNums(num_vars),
          watches(2 * (num_vars + 1)),
          val(2 * (num_vars + 1), UNASSIGNED),
          flipped(num_vars + 1, 0),
          varLastVisit(num_vars + 1, 0),
          varComponent(num_vars + 1, 0),
          score(num_vars + 1, 0)
    {
        dstack.reserve(num_vars + 1);
        dstacklevel.reserve(num_vars + 1);
        head_stack.reserve(num_vars + 1);
        occurences.resize(num_vars + 1);
    }
    inline void assign(int lit);
    void unwindTo(size_t target);
    bool preProcessing();
    int decide() const;
    int unitPropagate();
    void advanceUnsatHead();
    bool backtrack();
    Result solve();
    cpp_int countComponent(const Component &comp);
    cpp_int splitComponent(const Component &comp);
};

Result Count(const Formula &formula);
Result CountCNF(const CNF &F);