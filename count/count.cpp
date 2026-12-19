#include "cache.h"
#include <queue>
#include <numeric>

// Assigns a lit and pushes it onto the decision stack
inline void ModelCounter::assign(int lit)
{
    val[lit] = TRUE;
    val[lit ^ 1] = FALSE;
    dstack.push_back(lit);
}

void ModelCounter::unwindTo(size_t target)
{
    while (dstack.size() > target)
    {
        int lit = dstack.back();
        val[lit] = UNASSIGNED;
        val[lit ^ 1] = UNASSIGNED;
        dstack.pop_back();
    }
}

// Initialises Watches, watchers,
bool ModelCounter::preProcessing()
{
    size_t numClauses = 0;
    for (size_t i = 0; i < clauses.size(); i++)
    {
        Clause c = std::move(clauses[i]);
        std::sort(c.begin(), c.end());
        c.erase(std::unique(c.begin(), c.end()), c.end());

        bool tautology = false;
        for (size_t k = 0; k + 1 < c.size(); k++)
        {
            if ((c[k] ^ 1) == c[k + 1])
            {
                tautology = true;
                break;
            }
        }
        if (tautology)
            continue;
        if (c.empty())
            return false;
        if (c.size() == 1)
        {
            const int8_t v = val[c[0]];
            if (v == FALSE)
                return false;
            if (v == UNASSIGNED)
                assign(c[0]);
            continue;
        }
        clauses[numClauses++] = std::move(c);
    }
    clauses.resize(numClauses);
    std::sort(clauses.begin(), clauses.end(),
              [](const Clause &a, const Clause &b)
              { return a.size() < b.size(); });

    for (size_t i = 0; i < clauses.size(); i++)
    {
        const Clause &cur = clauses[i];
        watches[cur[0]].push_back({static_cast<int>(i), cur[1]});
        watches[cur[1]].push_back({static_cast<int>(i), cur[0]});
        for (const int &lit : cur)
            occurences[lit >> 1].push_back(i);
    }
    clauseComponent.resize(clauses.size(), 0);
    clauseLastVisit.resize(clauses.size(), 0);
    return true;
}

int ModelCounter::unitPropagate()
{
    while (prop_head < dstack.size())
    {
        const int falseLit = dstack[prop_head++] ^ 1;
        std::vector<Watcher> &watch = watches[falseLit];
        const size_t n = watch.size();
        size_t i = 0, j = 0;

        while (i < n)
        {
            const Watcher w = watch[i++];
            if (val[w.blocker] == TRUE)
            {
                watch[j++] = w;
                continue;
            }

            Clause &clause = clauses[w.clause_index];
            if (clause[0] == falseLit)
                std::swap(clause[0], clause[1]);

            const int first = clause[0];
            if (first != w.blocker && val[first] == TRUE)
            {
                watch[j++] = {w.clause_index, first};
                continue;
            }

            bool foundReplacement = false;
            for (size_t k = 2; k < clause.size(); k++)
            {
                if (val[clause[k]] != FALSE)
                {
                    std::swap(clause[1], clause[k]);
                    watches[clause[1]].push_back({w.clause_index, first});
                    foundReplacement = true;
                    break;
                }
            }
            if (foundReplacement)
                continue;

            watch[j++] = {w.clause_index, first};

            if (val[first] == FALSE)
            {
                while (i < n)
                    watch[j++] = watch[i++];
                watch.resize(j);
                prop_head = dstack.size();
                return w.clause_index;
            }

            assign(first);
        }
        watch.resize(j);
    }
    return -1;
}

cpp_int ModelCounter::splitComponent(const Component &comp)
{
    if (lastCall >= INT32_MAX - 2)
    {
        std::fill(varLastVisit.begin(), varLastVisit.end(), 0);
        std::fill(clauseLastVisit.begin(), clauseLastVisit.end(), 0);
        lastCall = 0;
    }
    const int scopeStamp = ++lastCall;
    const int visitStamp = ++lastCall;

    for (const int &cid : comp.clause_indices)
    {
        const Clause &c = clauses[cid];
        bool sat = (val[c[0]] == TRUE || val[c[1]] == TRUE);
        if (!sat && val[c[0]] == UNASSIGNED && val[c[1]] == UNASSIGNED)
        {
            for (size_t k = 2; k < c.size(); k++)
            {
                if (val[c[k]] == TRUE)
                {
                    sat = true;
                    break;
                }
            }
        }
        if (!sat)
        {
            clauseLastVisit[cid] = scopeStamp;
            clauseComponent[cid] = -1;
        }
    }
    std::vector<Component> children;
    static thread_local std::vector<int> bfsqueue;
    bfsqueue.reserve(comp.prop.size());
    int freeVars = 0;

    for (const int &var : comp.prop)
    {
        if (val[var << 1] != UNASSIGNED || varLastVisit[var] == visitStamp)
            continue;

        const int newComponentNumber = static_cast<int>(children.size());
        children.emplace_back();
        bool hasClause = false;

        bfsqueue.clear();
        bfsqueue.push_back(var);
        varLastVisit[var] = visitStamp;
        varComponent[var] = newComponentNumber;

        for (size_t head = 0; head < bfsqueue.size(); head++)
        {
            const int v = bfsqueue[head];

            for (const int &clause_index : occurences[v])
            {
                if (clauseLastVisit[clause_index] != scopeStamp)
                    continue;
                clauseLastVisit[clause_index] = visitStamp;

                const Clause &clause = clauses[clause_index];
                bool sat = false;
                for (const int &lit : clause)
                    if (val[lit] == TRUE)
                    {
                        sat = true;
                        break;
                    }
                if (sat)
                {
                    clauseComponent[clause_index] = -1;
                    continue;
                }
                clauseComponent[clause_index] = newComponentNumber;
                hasClause = true;
                for (const int &lit : clause)
                {
                    const int w = lit >> 1;
                    if (val[lit] == UNASSIGNED && varLastVisit[w] != visitStamp)
                    {
                        varLastVisit[w] = visitStamp;
                        varComponent[w] = newComponentNumber;
                        bfsqueue.push_back(w);
                    }
                }
            }
        }

        if (!hasClause)
        {
            children.pop_back();
            varComponent[var] = -1;
            freeVars++;
        }
    }

    if (children.empty())
        return cpp_int(1) << freeVars;

    for (const int &var : comp.prop)
        if (varLastVisit[var] == visitStamp && varComponent[var] >= 0)
            children[varComponent[var]].prop.push_back(var);

    for (const int &cid : comp.clause_indices)
        if (clauseLastVisit[cid] == visitStamp && clauseComponent[cid] >= 0)
            children[clauseComponent[cid]].clause_indices.push_back(cid);

    if (children.size() > 1)
    {
        std::sort(children.begin(), children.end(),
                  [](const Component &a, const Component &b)
                  { return a.prop.size() < b.prop.size(); });
    }

    cpp_int result = 1;
    for (size_t i = 0; i < children.size(); i++)
    {
        cpp_int r;
        const Component &child = children[i];
        if (child.prop.size() >= 3 && child.clause_indices.size() >= 2)
        {
            const auto [h1, h2] = hashComponent(child);
            const size_t bucket = (h1 & CACHE_MASK) << 1;

            if (compCache[bucket].cacheKey == curKey && compCache[bucket].h1 == h1 && compCache[bucket].h2 == h2)
            {
                r = compCache[bucket].count;
                cache_hits++;
            }
            else if (compCache[bucket + 1].cacheKey == curKey && compCache[bucket + 1].h1 == h1 && compCache[bucket + 1].h2 == h2)
            {
                std::swap(compCache[bucket], compCache[bucket + 1]);
                r = compCache[bucket].count;
                cache_hits++;
            }
            else
            {
                r = countComponent(child);
                compCache[bucket + 1] = std::move(compCache[bucket]);
                compCache[bucket] = {h1, h2, r, curKey};
                cache_misses++;

#ifdef DEBUG
                if (seenComponents.insert({h1, h2}).second)
                    compulsory_misses++;
                else
                    eviction_misses++;
#endif
            }
        }
        else
        {
            r = countComponent(child);
        }

        if (r == 0)
            return 0;
        if (i == 0)
            result = r;
        else
            result *= r;
    }
    if (freeVars > 0)
        result <<= freeVars;
    return result;
}

cpp_int ModelCounter::countComponent(const Component &comp)
{
    cpp_int result = 0;
    for (const int &clause_index : comp.clause_indices)
        for (const int &lit : clauses[clause_index])
            if (val[lit] == UNASSIGNED)
                score[lit >> 1]++;
    int bestvar = 0;
    int bestScore = -1;
    for (const int &var : comp.prop)
    {
        if (val[var << 1] == UNASSIGNED && score[var] > bestScore)
        {
            bestvar = var;
            bestScore = score[var];
        }
        score[var] = 0;
    }

    if (bestvar == 0)
        return 1;
    decisions++;

    const size_t head = dstack.size();
    for (int lit = bestvar << 1; lit <= ((bestvar << 1) ^ 1); lit++)
    {
        assign(lit);
        if (unitPropagate() == -1)
            result += splitComponent(comp);
        else
            conflicts++;
        while (dstack.size() > head)
        {
            const int l = dstack.back();
            val[l] = UNASSIGNED;
            val[l ^ 1] = UNASSIGNED;
            dstack.pop_back();
        }
        prop_head = head;
    }
    return result;
}

Result ModelCounter::solve()
{
    cache_hits = 0;
    cache_misses = 0;
#ifdef DEBUG
    compulsory_misses = 0;
    eviction_misses = 0;
    seenComponents.clear();
#endif
    if (++curKey == 0)
    {
        for (auto &entry : compCache)
            entry.cacheKey = 0;
        curKey = 1;
    }

    if (!preProcessing())
    {
        conflicts++;
        return {false, conflicts, decisions, 0};
    }

    prop_head = 0;
    if (unitPropagate() != -1)
    {
        conflicts++;
        return {false, conflicts, decisions, 0};
    }

    Component comp;
    comp.prop.reserve(propNums);
    for (int v = 1; v <= propNums; v++)
        if (val[v << 1] == UNASSIGNED)
            comp.prop.push_back(v);

    comp.clause_indices.resize(clauses.size());
    std::iota(comp.clause_indices.begin(), comp.clause_indices.end(), 0);

    satAssignments = splitComponent(comp);
    return {satAssignments > 0, conflicts, decisions, satAssignments};
}

Result CountClauses(Clauses &clauses, int propNums)
{
    ModelCounter counter(clauses, propNums);
    return counter.solve();
}

Result Count(const Formula &formula)
{
    std::pair<CNF, std::vector<std::string>> tseitinEncoded = TseitinEncodedCNF(formula);
    return CountCNF(tseitinEncoded.first);
}

Result CountCNF(const CNF &F)
{
    const auto &set_clauses = F.getClauses();
    Clauses clauses;
    clauses.reserve(set_clauses.size());
    for (const auto &s : set_clauses)
        clauses.emplace_back(s.begin(), s.end());
    return CountClauses(clauses, F.propNums());
}