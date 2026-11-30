
#ifndef MAIN_H
#define MAIN_H

using namespace std;

std::any ExecuteFunction(const string& functionName, const vector<std::any>& inputVarVals);
std::any EvalExpression(const string& ex, unordered_map<string, std::any>& variableValues);

#endif
