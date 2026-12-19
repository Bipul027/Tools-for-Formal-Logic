#include "cnf/cnf.h"
#include "count/cache.h"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <iostream>
#include <iterator>
#include <set>
#include <sstream>
#include <string>
#include <sys/resource.h>
#include <vector>

using Clock = std::chrono::steady_clock;

struct ParsedDimacs
{
    CNF cnf;
    int declared_vars = 0;
    int declared_clauses = 0;
};

static ParsedDimacs parseDimacsCNF(const std::string &input)
{
    ParsedDimacs out;
    std::istringstream iss(input);
    std::string line;
    std::set<int> clause;

    while (std::getline(iss, line))
    {
        size_t pos = 0;
        while (pos < line.size() && std::isspace(static_cast<unsigned char>(line[pos])))
            pos++;
        if (pos >= line.size() || line[pos] == 'c' || line[pos] == '%')
            continue;

        if (line[pos] == 'p')
        {
            std::istringstream header(line.substr(pos + 1));
            std::string fmt;
            if (header >> fmt >> out.declared_vars >> out.declared_clauses)
                continue;
        }

        std::istringstream tokens(line.substr(pos));
        int lit_val = 0;
        while (tokens >> lit_val)
        {
            if (lit_val == 0)
            {
                if (!clause.empty())
                {
                    out.cnf.addClause(std::move(clause));
                    clause.clear();
                }
            }
            else
            {
                const int var = std::abs(lit_val);
                const int lit = (lit_val < 0) ? (2 * var + 1) : (2 * var);
                clause.insert(lit);
            }
        }
    }

    if (!clause.empty())
        out.cnf.addClause(std::move(clause));

    return out;
}

int main()
{
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);

    rlimit rl;
    if (getrlimit(RLIMIT_STACK, &rl) == 0 && rl.rlim_cur < rl.rlim_max)
    {
        rl.rlim_cur = rl.rlim_max;
        setrlimit(RLIMIT_STACK, &rl);
    }

    std::string s((std::istreambuf_iterator<char>(std::cin)), std::istreambuf_iterator<char>());
    ParsedDimacs parsed = parseDimacsCNF(s);

    const auto &set_clauses = parsed.cnf.getClauses();
    Countnamespace::Clauses clauses;
    clauses.reserve(set_clauses.size());
    for (const auto &cl : set_clauses)
        clauses.emplace_back(cl.begin(), cl.end());

    const int num_vars = std::max(parsed.declared_vars, parsed.cnf.propNums());

    auto start = Clock::now();
    Result NumSat = CountClauses(clauses, num_vars);
    auto end = Clock::now();
    const double elapsed_counting = std::chrono::duration<double>(end - start).count();

    std::cout << "===============MODEL COUNTING============\n";
    std::cout << (NumSat.sat ? "SATISFIABLE" : "UNSAT") << "\n";
    std::cout << "SAT assignments: " << NumSat.satAssignments << "\n";
    std::cout << "Conflicts: " << NumSat.conflicts << "\n";
    std::cout << "Decisions: " << NumSat.decisions << "\n";
    std::cout << "Model Counting Time: " << elapsed_counting << " seconds\n";
    std::cout << "Cache Hits: " << cache_hits << "\n";
    std::cout << "Cache Misses: " << cache_misses << "\n";
#ifdef DEBUG
    std::cout << "Compulsory misses: " << compulsory_misses << "\n";
    std::cout << "Eviction misses: " << eviction_misses << "\n";
#endif
    return 0;
}