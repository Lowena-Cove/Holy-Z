
#include <iostream>
#include <fstream>
#include <string>
//bool DEVELOPER_MESSAGES = true;
#define DEVELOPER_MESSAGES false
#define EXAMPLE_PROJECT false
#define NAMEVERSION "Holy Z v2.2.0-alpha (Holy C Enhanced)"

#if defined(__unix__)
#define UNIX true
#define WINDOWS false
#elif defined(_MSC_VER)
#define UNIX false
#define WINDOWS true
#endif

#include <regex>
#include <limits>
#include <algorithm>
#include <cstdlib>
#include <sstream>
#include <any>
#include <unordered_map>
#include <stdio.h>
#include <codecvt>
#include <thread>

#if UNIX
#include <unistd.h>
#include <filesystem>
#elif WINDOWS
#include <windows.h>
#endif

#include "eval.h"
#include "strops.h"
#include "builtin.h"
#include "main.h"
#include "anyops.h"
#include "system_control.h"

#include "ZS.h"

using namespace std;
using std::any_cast;

// Helper function for case-insensitive keyword comparison
inline bool IsKeyword(const string& token, const string& keyword) {
	return toLower(token) == toLower(keyword);
}

unordered_map<string, std::any> globalVariableValues;
unordered_map<string, vector<vector<string>>> functionValues;

// Memory heap for dynamic allocation
MemoryHeap globalMemoryHeap;

// Immutability tracking - Rust-inspired
unordered_map<string, bool> immutableVariables;  // true if variable is immutable (let)
unordered_map<string, bool> borrowedVariables;   // true if variable is borrowed (borrowed reference)

// Holy C mode flags
bool holyCMode = false;
bool shellMode = false;

// Split a single source line into tokens on whitespace, but never inside a
// string literal. Used both by the parser and by code that synthesises a
// statement from a fragment such as a `for` loop clause.
vector<string> TokenizeStatement(const string& line)
{
	vector<string> tokens;
	string current;
	bool inQuotes = false;

	for (size_t c = 0; c < line.size(); c++)
	{
		char ch = line[c];

		if (ch == '\"' && !isEscaped(line, static_cast<int>(c)))
			inQuotes = !inQuotes;

		if (!inQuotes && (ch == ' ' || ch == '\t'))
		{
			if (!current.empty())
			{
				tokens.push_back(current);
				current.clear();
			}
			continue;
		}

		current += ch;
	}

	if (!current.empty())
		tokens.push_back(current);

	return tokens;
}

// Top-level statements of the most recently parsed script. These are the lines
// that were not part of a `func`, `class` or variable declaration, and they are
// executed when a script has no Main() to call.
vector<vector<string>> globalTopLevelStatements;

// Native (C++) builtins. These are exposed to scripts without needing a wrapper
// function in ZSContents, so `print getOsName()` works directly. Each entry
// maps a script-visible name to a native implementation.
struct NativeBuiltin
{
	const char* name;
	std::any (*fn)(const vector<std::any>&);
};

// Fetch an argument, falling back to `fallback` when it was not supplied. The
// fallback is a plain string so that a missing argument yields a real `string`
// value rather than a `const char*`, which no conversion could read back.
std::any Arg(const string& fallback, const vector<std::any>& args, size_t index)
{
	return index < args.size() ? args[index] : std::any(fallback);
}

std::any Arg(int fallback, const vector<std::any>& args, size_t index)
{
	return index < args.size() ? args[index] : std::any(fallback);
}

std::any Arg(float fallback, const vector<std::any>& args, size_t index)
{
	return index < args.size() ? args[index] : std::any(fallback);
}

std::any NativeFileRead(const vector<std::any>& a) { return FileSystem::fileRead(AnyAsString(Arg("", a, 0))); }
std::any NativeFileWrite(const vector<std::any>& a) { return FileSystem::fileWrite(AnyAsString(Arg("", a, 0)), AnyAsString(Arg("", a, 1))); }
std::any NativeFileDelete(const vector<std::any>& a) { return FileSystem::fileDelete(AnyAsString(Arg("", a, 0))); }
std::any NativeFileExists(const vector<std::any>& a) { return FileSystem::fileExists(AnyAsString(Arg("", a, 0))); }
std::any NativeListDir(const vector<std::any>& a)
{
	// Returned as a script array so that `listDir(".")[0]` and
	// `arrayLength(listDir("."))` work.
	vector<std::any> items;
	for (const string& entry : FileSystem::listDir(AnyAsString(Arg(".", a, 0))))
		items.push_back(entry);
	return items;
}
std::any NativeAbsolutePath(const vector<std::any>& a) { return FileSystem::getAbsolutePath(AnyAsString(Arg("", a, 0))); }
std::any NativeExecuteCommand(const vector<std::any>& a) { return Process::executeCommand(AnyAsString(Arg("", a, 0))); }
std::any NativeExecuteAsync(const vector<std::any>& a) { return Process::executeAsync(AnyAsString(Arg("", a, 0))); }
std::any NativeKillProcess(const vector<std::any>& a) { return Process::killProcess(AnyAsInt(Arg(0, a, 0))); }
std::any NativeGetEnv(const vector<std::any>& a) { return Environment::getEnv(AnyAsString(Arg("", a, 0))); }
std::any NativeSetEnv(const vector<std::any>& a) { return Environment::setEnv(AnyAsString(Arg("", a, 0)), AnyAsString(Arg("", a, 1))); }
std::any NativeGetWorkingDir(const vector<std::any>& a) { (void)a; return Environment::getWorkingDir(); }
std::any NativeSetWorkingDir(const vector<std::any>& a) { return Environment::setWorkingDir(AnyAsString(Arg("", a, 0))); }
std::any NativeGetUsername(const vector<std::any>& a) { (void)a; return Environment::getUsername(); }
std::any NativeGetHostname(const vector<std::any>& a) { (void)a; return Environment::getHostname(); }
std::any NativeGetCpuCount(const vector<std::any>& a) { (void)a; return SystemInfo::getCpuCount(); }
std::any NativeGetTotalMemory(const vector<std::any>& a) { (void)a; return SystemInfo::getTotalMemory(); }
std::any NativeGetFreeMemory(const vector<std::any>& a) { (void)a; return SystemInfo::getFreeMemory(); }
std::any NativeGetOsName(const vector<std::any>& a) { (void)a; return SystemInfo::getOsName(); }
std::any NativeGetOsVersion(const vector<std::any>& a) { (void)a; return SystemInfo::getOsVersion(); }
std::any NativeGetCpuUsage(const vector<std::any>& a) { (void)a; return static_cast<float>(SystemInfo::getCpuUsage()); }
std::any NativeGetProcessMemory(const vector<std::any>& a) { (void)a; return SystemInfo::getProcessMemory(); }
std::any NativeGetDiskSpace(const vector<std::any>& a) { return SystemInfo::getDiskSpace(AnyAsString(Arg(".", a, 0))); }
std::any NativeTime(const vector<std::any>& a) { (void)a; return static_cast<long long>(time(nullptr)); }

// String helpers that the language needs but the builtin library lacks.
std::any NativeStrLen(const vector<std::any>& a) { return static_cast<int>(AnyAsString(Arg("", a, 0)).size()); }
std::any NativeStrUpper(const vector<std::any>& a)
{
	string s = AnyAsString(Arg("", a, 0));
	transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return toupper(c); });
	return s;
}
std::any NativeStrLower(const vector<std::any>& a)
{
	string s = AnyAsString(Arg("", a, 0));
	transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return tolower(c); });
	return s;
}
std::any NativeStrContains(const vector<std::any>& a)
{
	return AnyAsString(Arg("", a, 0)).find(AnyAsString(Arg("", a, 1))) != string::npos;
}
std::any NativeStrIndexOf(const vector<std::any>& a)
{
	size_t pos = AnyAsString(Arg("", a, 0)).find(AnyAsString(Arg("", a, 1)));
	return pos == string::npos ? -1 : static_cast<int>(pos);
}
std::any NativeStrSubstring(const vector<std::any>& a)
{
	string s = AnyAsString(Arg("", a, 0));
	int start = AnyAsInt(Arg(0, a, 1));
	int len = AnyAsInt(Arg(static_cast<int>(s.size()), a, 2));
	if (start < 0) start = 0;
	if (start > static_cast<int>(s.size())) return string();
	return s.substr(start, len);
}
std::any NativeStrReplace(const vector<std::any>& a)
{
	return replace(AnyAsString(Arg("", a, 0)), AnyAsString(Arg("", a, 1)), AnyAsString(Arg("", a, 2)));
}
std::any NativeStrSplit(const vector<std::any>& a)
{
	string separator = AnyAsString(Arg(",", a, 1));
	if (separator.empty())
		separator = ",";

	LogWarning("DBG strSplit nargs=" + to_string(a.size())
		+ " arg0=[" + AnyAsString(Arg("", a, 0)) + "]"
		+ " arg1=[" + AnyAsString(Arg("", a, 1)) + "]"
		+ " sep=[" + separator + "]");

	vector<std::any> result;
	for (const string& part : split(AnyAsString(Arg("", a, 0)), separator[0]))
		result.push_back(part);
	return result;
}
std::any NativeStrTrim(const vector<std::any>& a) { return trim(AnyAsString(Arg("", a, 0))); }

// Array helpers. A script array is a vector of values; indexing out of range
// yields null rather than terminating the interpreter.
std::any NativeArrayLength(const vector<std::any>& a)
{
	try { return static_cast<int>(any_cast<const vector<std::any>&>(a.at(0)).size()); }
	catch (...) { return 0; }
}
std::any NativeArrayPush(const vector<std::any>& a)
{
	if (a.size() < 2)
		return a.empty() ? nullType : a.at(0);
	vector<std::any> items;
	try { items = any_cast<const vector<std::any>&>(a.at(0)); }
	catch (...) { items.clear(); }
	items.push_back(a.at(1));
	return items;
}
std::any NativeArrayGet(const vector<std::any>& a)
{
	try
	{
		const vector<std::any>& items = any_cast<const vector<std::any>&>(a.at(0));
		int index = AnyAsInt(a.at(1));
		if (index < 0 || index >= static_cast<int>(items.size()))
			return nullType;
		return items[index];
	}
	catch (...) { return nullType; }
}
std::any NativeArrayJoin(const vector<std::any>& a)
{
	string separator = a.size() > 1 ? AnyAsString(a.at(1)) : ",";
	try
	{
		const vector<std::any>& items = any_cast<const vector<std::any>&>(a.at(0));
		string out;
		for (size_t i = 0; i < items.size(); i++)
		{
			if (i > 0)
				out += separator;
			out += AnyAsString(items[i]);
		}
		return out;
	}
	catch (...) { return string(); }
}
std::any NativeArraySlice(const vector<std::any>& a)
{
	try
	{
		const vector<std::any>& items = any_cast<const vector<std::any>&>(a.at(0));
		int start = AnyAsInt(Arg(0, a, 1));
		int count = AnyAsInt(Arg(static_cast<int>(items.size()), a, 2));
		vector<std::any> result;
		for (int i = max(0, start); i < static_cast<int>(items.size()) && i < start + count; i++)
			result.push_back(items[i]);
		return result;
	}
	catch (...) { return vector<std::any>(); }
}

// Math helpers.
std::any NativeSqrt(const vector<std::any>& a) { return sqrtf(AnyAsFloat(Arg(0.0f, a, 0))); }
std::any NativePow(const vector<std::any>& a) { return powf(AnyAsFloat(Arg(0.0f, a, 0)), AnyAsFloat(Arg(0.0f, a, 1))); }
std::any NativeFloor(const vector<std::any>& a) { return static_cast<int>(floorf(AnyAsFloat(Arg(0.0f, a, 0)))); }
std::any NativeCeil(const vector<std::any>& a) { return static_cast<int>(ceilf(AnyAsFloat(Arg(0.0f, a, 0)))); }
std::any NativeMin(const vector<std::any>& a) { return min(AnyAsFloat(Arg(0.0f, a, 0)), AnyAsFloat(Arg(0.0f, a, 1))); }
std::any NativeMax(const vector<std::any>& a) { return max(AnyAsFloat(Arg(0.0f, a, 0)), AnyAsFloat(Arg(0.0f, a, 1))); }

// The registry of script-visible native builtins.
const vector<NativeBuiltin>& NativeBuiltins()
{
	static const vector<NativeBuiltin> builtins = {
		// File system
		{ "fileRead", NativeFileRead },
		{ "fileWrite", NativeFileWrite },
		{ "fileDelete", NativeFileDelete },
		{ "fileExists", NativeFileExists },
		{ "listDir", NativeListDir },
		{ "absolutePath", NativeAbsolutePath },
		// Process
		{ "executeCommand", NativeExecuteCommand },
		{ "executeAsync", NativeExecuteAsync },
		{ "killProcess", NativeKillProcess },
		// Environment
		{ "getEnv", NativeGetEnv },
		{ "setEnv", NativeSetEnv },
		{ "getWorkingDir", NativeGetWorkingDir },
		{ "setWorkingDir", NativeSetWorkingDir },
		{ "getUsername", NativeGetUsername },
		{ "getHostname", NativeGetHostname },
		// System information
		{ "getCpuCount", NativeGetCpuCount },
		{ "getTotalMemory", NativeGetTotalMemory },
		{ "getFreeMemory", NativeGetFreeMemory },
		{ "getOsName", NativeGetOsName },
		{ "getOsVersion", NativeGetOsVersion },
		{ "getCpuUsage", NativeGetCpuUsage },
		{ "getProcessMemory", NativeGetProcessMemory },
		{ "getDiskSpace", NativeGetDiskSpace },
		{ "time", NativeTime },
		// String helpers
		{ "strlen", NativeStrLen },
		{ "strUpper", NativeStrUpper },
		{ "strLower", NativeStrLower },
		{ "strContains", NativeStrContains },
		{ "strIndexOf", NativeStrIndexOf },
		{ "strSubstring", NativeStrSubstring },
		{ "strReplace", NativeStrReplace },
		{ "strSplit", NativeStrSplit },
		{ "strTrim", NativeStrTrim },
		// Array helpers
		{ "arrayLength", NativeArrayLength },
		{ "arrayPush", NativeArrayPush },
		{ "arrayGet", NativeArrayGet },
		{ "arrayJoin", NativeArrayJoin },
		{ "arraySlice", NativeArraySlice },
		// Math helpers
		{ "sqrt", NativeSqrt },
		{ "pow", NativePow },
		{ "floor", NativeFloor },
		{ "ceil", NativeCeil },
		{ "min", NativeMin },
		{ "max", NativeMax },
	};
	return builtins;
}

// Look up a native builtin by script-visible name. Returns nullptr if absent.
std::any (*FindNativeBuiltin(const string& name))(const vector<std::any>&)
{
	for (const NativeBuiltin& builtin : NativeBuiltins())
		if (toLower(name) == toLower(builtin.name))
			return builtin.fn;
	return nullptr;
}

// Current execution context for 'this' keyword
ClassInstance* currentThisContext = nullptr;

std::any GetVariableValue(const string& varName, const unordered_map<string, std::any>& variableValues)
{
	string classSubComponent;
	string baseName = trim(varName);

	if (count(varName, '.') > 0)
	{
		classSubComponent = trim(varName.substr(indexInStr(varName, '.') + 1, -1));
		baseName = trim(split(varName, '.')[0]);
	}

	// Handle 'this' keyword
	if (baseName == "this")
	{
		if (currentThisContext != nullptr)
		{
			if (classSubComponent.empty())
				return *currentThisContext;
			else
				return GetClassAttribute(*currentThisContext, classSubComponent);
		}
	}

	std::any outputValue = nullType;

	auto iA = variableValues.find(baseName);
	auto iB = globalVariableValues.find(baseName);
	if (iA != variableValues.end())
		outputValue = iA->second;
	else if (iB != globalVariableValues.end())
		outputValue = iB->second;
	else
		outputValue = varName;

	if (count(varName, '.') > 0 && outputValue.has_value())
		return GetClassSubComponent(outputValue, classSubComponent);
	else
		return outputValue;
}

// Check if there is a variable with the specified name
bool IsVar(const string& varName, const unordered_map<string, std::any>& variableValues)
{
	// Handle 'this' keyword
	if (split(varName, '.')[0] == "this")
		return currentThisContext != nullptr;
	
	// Handle class static access (ClassName.staticMember)
	string baseName = split(varName, '.')[0];
	if (globalClassDefinitions.find(baseName) != globalClassDefinitions.end())
		return true;
	
	if (split(varName, '.')[0] == "ZS")
		return false;

	if (variableValues.find(split(varName, '.')[0]) != variableValues.end())
		return true;

	return false;
}

// Return a vector of values that correspond to a vector of input variable names
vector<std::any> VarValues(const vector<string>& varNames, unordered_map<string, std::any>& variableValues)
{
	vector<std::any> realValues;

	for (int varIndex = 0; varIndex < varNames.size(); varIndex++)
	{
		string varName = trim(varNames.at(varIndex));

		//realValues.push_back(EvalExpression(varName, variableValues));
		auto iA = variableValues.find(varName);
		if (iA != variableValues.end())
		{
			realValues.push_back(iA->second);
		}
		else
		{
			auto iB = globalVariableValues.find(varName);
			if (iB != globalVariableValues.end())
				realValues.push_back(iB->second);
			else
				realValues.push_back(EvalExpression(varName, variableValues));
		}
	}

	return realValues;
}

void printVarValues(const vector<string>& vec, unordered_map<string, std::any>& variableValues)
{
	cout << "<";
	for (int i = 0; i < vec.size(); i++)
	{
		cout << AnyAsString(GetVariableValue(vec.at(i), globalVariableValues));
		cout << AnyAsString(GetVariableValue(vec.at(i), variableValues));
		cout << " | ";
	}
	cout << ">";
	cout << endl;
}


// Function lookup. The language is documented as case-insensitive, so a name
// matches regardless of case; this is what lets `printl(...)` reach the builtin
// `Printl` rather than being treated as a keyword of the same name.
bool IsFunction(const string& funcName)
{
	if (functionValues.find(funcName) != functionValues.end())
		return true;

	for (const auto& entry : functionValues)
		if (toLower(entry.first) == toLower(funcName))
			return true;

	return false;
}
bool IsClass(const string& className)
{
	if (globalClassDefinitions.find(className) != globalClassDefinitions.end())
		return true;
	else
		return false;
}
bool IsZSFunction(const string& funcName)
{
	return startsWith(funcName, "ZS.");
}

bool IsHolyCFunction(const string& funcName)
{
	// List of built-in Holy C functions
	static const vector<string> holyCFunctions = {
		"ToInt", "ToFloat", "ToStr", "ToBool",
		"typeof", "TypeOf", "typecheck", "TypeCheck", "istype", "IsType",
		"malloc", "Malloc", "free", "Free", "addressof", "AddressOf", "ptr",
		"deref", "Deref", "dereference", "setvalue", "SetValue",
		"send", "Send", "hasmethod", "HasMethod", "getmethod", "GetMethod",
		// Result/Option functions (Rust-like)
		"Ok", "Err", "Some", "None", "isOk", "IsOk", "isErr", "IsErr", 
		"isSome", "IsSome", "isNone", "IsNone", "unwrap", "Unwrap",
		"expect", "Expect", "unwrapOr", "UnwrapOr", "match", "Match"
	};
	
	for (const auto& func : holyCFunctions) {
		if (toLower(funcName) == toLower(func))
			return true;
	}
	return false;
}

// Forward declarations
bool ReadFileContents(const string& path, string& outContents);
std::any ExecuteHolyCFunction(const string& functionName, const vector<std::any>& args);
std::any ExecuteFunction(const string& functionName, const vector<std::any>& inputVarVals);
bool IsFunction(const string& funcName);
bool IsZSFunction(const string& funcName);
bool IsHolyCFunction(const string& funcName);
bool IsClass(const string& className);
bool IsCallable(const string& name);
bool IsLanguageKeyword(const string& name);
std::any CallCallable(const string& name, const vector<std::any>& args);
std::any (*FindNativeBuiltin(const string& name))(const vector<std::any>&);
vector<string> SplitTopLevel(const string& str, const string& op);
size_t FindTopLevelOp(const string& str, const string& op, size_t from = 0);
string StripQuotes(const string& s);
string EscapeForEmbedding(const string& s);
string MethodToFunction(const string& method);
vector<string> ParseParameterList(const string& args);

// Invoke a callable by name, resolving script functions, native builtins, Holy C
// helpers and ZS.* functions in that order. Centralising this keeps every call
// site from having to repeat the same chain of lookups (and from forgetting
// one, which is how several builtins ended up unreachable from scripts).
std::any CallCallable(const string& name, const vector<std::any>& args)
{
	if (IsFunction(name))
		return ExecuteFunction(name, args);

	std::any (*nativeFn)(const vector<std::any>&) = FindNativeBuiltin(name);
	if (nativeFn != nullptr)
		return nativeFn(args);

	if (IsHolyCFunction(name))
		return ExecuteHolyCFunction(name, args);

	if (IsZSFunction(name))
		return ZSFunction(name, args);

	return nullType;
}

// True when `name` refers to something callable in the current program.
bool IsCallable(const string& name)
{
	return IsFunction(name)
		|| FindNativeBuiltin(name) != nullptr
		|| IsHolyCFunction(name)
		|| IsZSFunction(name);
}

// Reserved words. These are structural, never values, so the expression
// evaluator must leave them alone instead of substituting them. `printl` is
// deliberately absent: it names a real builtin function, and listing it here
// stopped `Printl(...)` from ever resolving.
bool IsLanguageKeyword(const string& name)
{
	static const vector<string> keywords = {
		"if", "else", "while", "for", "return", "func", "class", "global",
		"break", "continue", "let", "mut", "var", "const", "true", "false",
		"null", "include", "and", "or", "not", "defer"
	};
	for (const string& keyword : keywords)
		if (toLower(name) == keyword)
			return true;

	return false;
}

std::any ProcessLine(const vector<vector<string>>& words, int& lineNum, unordered_map<string, std::any>& variableValues);
void RunREPL();

// Given the index of a '(' in `expr`, return the text between it and its
// matching ')' along with the index just past that ')'. Returns false when the
// parentheses are unbalanced. Unlike betweenChars(), this is anchored to one
// specific call, so sibling and nested calls are handled correctly.
bool ExtractCallArguments(const string& expr, size_t openIndex, string& argsOut, size_t& endIndex)
{
	if (openIndex >= expr.size() || expr[openIndex] != '(')
		return false;

	int depth = 0;
	bool inQuotes = false;

	for (size_t i = openIndex; i < expr.size(); i++)
	{
		if (expr[i] == '\"' && !isEscaped(expr, static_cast<int>(i)))
			inQuotes = !inQuotes;

		if (inQuotes)
			continue;

		if (expr[i] == '(')
			depth++;
		else if (expr[i] == ')')
		{
			depth--;
			if (depth == 0)
			{
				argsOut = expr.substr(openIndex + 1, i - openIndex - 1);
				endIndex = i + 1;
				return true;
			}
		}
	}

	return false;
}

// True when `s` is a plain numeric literal such as "42", "3.5" or "-7".
// These must be converted to real numbers rather than being handed to variable
// lookup, otherwise a float literal like "3.5" is returned as the *string*
// "3.5" and every numeric operation on it silently fails.
bool IsNumericLiteral(const string& s)
{
	if (s.empty())
		return false;

	size_t i = 0;
	if (s[i] == '-' || s[i] == '+')
		i++;
	if (i >= s.size())
		return false;

	bool sawDigit = false;
	bool sawDot = false;

	for (; i < s.size(); i++)
	{
		if (isdigit(static_cast<unsigned char>(s[i])))
			sawDigit = true;
		else if (s[i] == '.' && !sawDot)
			sawDot = true;
		else
			return false;
	}

	return sawDigit;
}

std::any EvalExpression(const string& ex, unordered_map<string, std::any>& variableValues)
{
	string expression = trim(ex);
	bool inQuotes = false;

#if DEVELOPER_MESSAGES == true
	//InterpreterLog("	old expression: |" + expression + "|");
#endif

	bool isFunc = IsFunction(split(expression, '(')[0]);
	bool isZS = split(expression, '.')[0] == "ZS";

	// A bare numeric literal is a value in its own right. Whole numbers become
	// ints so that `int x = 5` and integer arithmetic keep working; anything
	// with a decimal point becomes a float.
	if (IsNumericLiteral(expression))
	{
		if (expression.find('.') == string::npos)
			return stoi(expression);
		return stof(expression);
	}

	// A whole expression that is a single quoted string literal is a string.
	// This must be checked before variable lookup, which splits on '.' for
	// class-member access and would truncate a literal such as "a.txt".
	if (expression.size() >= 2 && expression.front() == '\"' && expression.back() == '\"'
		&& count(expression, '\"') == 2)
		return string(StringRaw(expression));

	// A whole expression that is nothing but a call, e.g. `getUsername()`. This
	// is handled before substitution so that a call returning a string keeps its
	// value instead of being spliced into the surrounding text.
	{
		string callee = split(expression, '(')[0];
		if (expression.find('(') != string::npos
			&& endsWith(expression, ")")
			&& FindTopLevelOp(expression, "+") == string::npos
			&& FindTopLevelOp(expression, "-") == string::npos
			&& FindTopLevelOp(expression, "*") == string::npos
			&& FindTopLevelOp(expression, "/") == string::npos
			&& FindTopLevelOp(expression, "^") == string::npos
			&& count(trim(callee), '.') == 0
			&& IsCallable(trim(callee)))
		{
			string insideFunArgs = betweenChars(expression, '(', ')');
			vector<string> argList = splitNoOverlap(insideFunArgs, ',', '(', ')');
			vector<std::any> funcArgs = VarValues(argList, variableValues);
			return CallCallable(trim(callee), funcArgs);
		}
	}

	// Array indexing: `name[index]`. Handled before anything else so that a
	// subscript on a variable is not mistaken for a call or left unevaluated.
	{
		size_t bracket = expression.find('[');
		if (bracket != string::npos && endsWith(expression, "]"))
		{
			string base = trim(expression.substr(0, bracket));
			string indexText = trim(expression.substr(bracket + 1, expression.size() - bracket - 2));

			// Only treat this as indexing when the base is a plain name.
			if (!base.empty() && base.find('(') == string::npos && indexText.find('(') == string::npos)
			{
				std::any container = GetVariableValue(base, variableValues);
				vector<string> indexParts = splitNoOverlap(indexText, ',', '(', ')');
				vector<std::any> indexArgs = VarValues(indexParts, variableValues);
				vector<std::any> callArgs;
				callArgs.push_back(container);
				for (const std::any& value : indexArgs)
					callArgs.push_back(value);
				return CallCallable("arrayGet", callArgs);
			}
		}
	}

	// A whole expression that is a single method call, e.g. `s.len()`.
	{
		string receiverAndMethod = split(expression, '(')[0];

		// `ZS.` names are built-in namespaces, not method receivers.
		if (startsWith(receiverAndMethod, "ZS."))
			receiverAndMethod = "";

		if (expression.find('(') != string::npos
			&& endsWith(expression, ")")
			&& count(receiverAndMethod, '.') > 0
			&& !IsLanguageKeyword(receiverAndMethod))
		{
			vector<string> nameParts = split(receiverAndMethod, '.');
			string methodName = toLower(nameParts.back());
			string receiverName = trim(unWrapVec(vector<string>(nameParts.begin(), nameParts.end() - 1)));
			string mapped = MethodToFunction(methodName);

			if (!receiverName.empty() && !mapped.empty())
			{
				string insideFunArgs = betweenChars(expression, '(', ')');
				vector<string> argList = splitNoOverlap(insideFunArgs, ',', '(', ')');
				vector<std::any> funcArgs;
				funcArgs.push_back(receiverName == "this" ? std::any() : GetVariableValue(receiverName, variableValues));
				for (const string& arg : argList)
					funcArgs.push_back(EvalExpression(arg, variableValues));
				return CallCallable(mapped, funcArgs);
			}
		}
	}

	// If no operations are applied, then return self
	if ((countOutsideParenthesis(expression, '+') == 0 && countOutsideParenthesis(expression, '-') == 0 && countOutsideParenthesis(expression, '*') == 0 && countOutsideParenthesis(expression, '/') == 0 && countOutsideParenthesis(expression, '^') == 0) || split(expression, '.')[0] == "ZS")
	{
		//bool isFunc = IsFunction(split(expression, '(')[0]);
		if (isFunc && !inQuotes)
		{
			// start -> FuncCall(0, x, OtherFunc(a))
			// changeto -> 0, x, OtherFunc(a)
			string insideFunArgs = betweenChars(expression, '(', ')');
			vector<string> argList = splitNoOverlap(insideFunArgs, ',', '(', ')');
			vector<std::any> funcArgs = VarValues(argList, variableValues);
			return ExecuteFunction(split(expression, '(')[0], funcArgs);
		}
		else if (IsCallable(split(expression, '(')[0]) && !inQuotes
			&& (count(split(expression, '(')[0], '.') == 0 || isZS))
		{
			string insideFunArgs = betweenChars(expression, '(', ')');
			vector<string> argList = splitNoOverlap(insideFunArgs, ',', '(', ')');
			vector<std::any> funcArgs = VarValues(argList, variableValues);
			return CallCallable(split(expression, '(')[0], funcArgs);
		}
		else
			return GetVariableValue(expression, variableValues);
	}

	string newExpression = "";
	inQuotes = false;

	for (int i = 0; i < expression.size(); i++)
	{
		if (expression[i] == '\"' && !isEscaped(newExpression, i))
			inQuotes = !inQuotes;

		if (isalpha(expression[i]) || expression[i] == '_')
		{
			string name = "";

			while (i < expression.size() && (isalpha(expression[i]) || isdigit(expression[i]) || expression[i] == '.' || expression[i] == '_'))
			{
				name += expression[i];
				i++;
			}

			// The identifier ends just before the character that stopped the
			// scan. When a '(' follows immediately, this is a call and the
			// arguments are taken from that call only.
			size_t callEnd = static_cast<size_t>(i);
			string callArgs;
			bool isCall = false;
			if (callEnd < expression.size() && expression[callEnd] == '(')
				isCall = ExtractCallArguments(expression, callEnd, callArgs, callEnd);

			// Method-call syntax: `value.method(args)`. The receiver is the
			// value already appended to newExpression; the method name and its
			// arguments are rewritten as a plain call so that a single
			// implementation handles both forms.
			// `ZS.` names are built-in namespaces, not method receivers.
			if (isCall && count(name, '.') > 0 && !inQuotes && !startsWith(name, "ZS."))
			{
				vector<string> nameParts = split(name, '.');
				string methodName = toLower(nameParts.back());
				string receiverName = trim(unWrapVec(vector<string>(nameParts.begin(), nameParts.end() - 1)));

				// Map method syntax onto the equivalent free function, so that
				// `s.len()` and `strlen(s)` are the same operation.
				string mapped = MethodToFunction(methodName);

				if (!receiverName.empty() && !mapped.empty())
				{
					std::any receiverValue = receiverName == "this"
						? std::any()
						: GetVariableValue(receiverName, variableValues);

					// The receiver was never appended separately: the whole
					// `receiver.method` was consumed as one identifier, so
					// nothing needs removing from newExpression here.
					vector<string> argList = splitNoOverlap(callArgs, ',', '(', ')');
					vector<std::any> funcArgs;
					funcArgs.push_back(receiverValue);
					for (const string& arg : argList)
						funcArgs.push_back(EvalExpression(arg, variableValues));

					std::any methodResult = CallCallable(mapped, funcArgs);

					if (methodResult.type() == typeid(string))
						newExpression += "\"" + EscapeForEmbedding(any_cast<string>(methodResult)) + "\"";
					else
						newExpression += AnyAsString(methodResult);

					i = static_cast<int>(callEnd) - 1;
					continue;
				}
			}

			// Holy C helpers (ToStr, Ok, Some, ...), native builtins and ZS.*
			// functions are all callable but are not registered as script
			// functions, so IsCallable covers them here.
			if (isCall && !inQuotes && IsCallable(name))
			{
				vector<string> argList = isCall
					? splitNoOverlap(callArgs, ',', '(', ')')
					: vector<string>{};
				vector<std::any> funcArgs = VarValues(argList, variableValues);

				std::any callResult = CallCallable(name, funcArgs);

				// A substituted value must be re-quoted when it is text.
				// Otherwise the later string/number split cannot tell a
				// returned string such as "Windows 11" apart from a bare
				// identifier, and concatenation collapses to an empty result.
				if (callResult.type() == typeid(string))
					newExpression += "\"" + EscapeForEmbedding(any_cast<string>(callResult)) + "\"";
				else
					newExpression += AnyAsString(callResult);

				i = static_cast<int>(callEnd) - 1;
			}
			else if (IsLanguageKeyword(name))
			{
				// Reserved words (if, while, return, ...) are never substituted;
				// replacing them would corrupt the surrounding text.
				newExpression += name;
				i--;
			}
			else
			{
				if (inQuotes)
				{
					newExpression += name;
				}
				else
				{
					// A substituted string variable is re-quoted for the same
					// reason as a call result: unquoted text is
					// indistinguishable from a bare identifier afterwards, so
					// `"x=" + f` produced nothing usable.
					std::any varValue = GetVariableValue(name, variableValues);
					if (varValue.type() == typeid(string))
						newExpression += "\"" + EscapeForEmbedding(any_cast<string>(varValue)) + "\"";
					else
						newExpression += AnyAsString(varValue);
				}
				i--;
			}
		}
		else
		{
			newExpression += expression[i];
		}
	}
#if DEVELOPER_MESSAGES == true
	//InterpreterLog("	new expression: |" + newExpression + "|");
#endif

	// `newExpression` now has every identifier and call replaced by its literal
	// value. Split it on top-level '+' operators and evaluate each part:
	//   - if any part is a string, the parts are concatenated
	//   - otherwise the parts are summed numerically
	// The previous implementation concatenated the raw text and discarded all
	// arithmetic, so `getTotalMemory() / 1024 / 1024` produced the unevaluated
	// expression instead of a result.
	vector<string> addParts = SplitTopLevel(newExpression, "+");

	if (addParts.size() == 1)
	{
		// A single term: evaluate numerically unless it is already text.
		string only = trim(addParts.at(0));
		if (only.find('\"') != string::npos)
			return StripQuotes(only);
		return evaluate(only);
	}

	bool anyString = false;
	vector<std::any> values;

	for (const string& part : addParts)
	{
		string term = trim(part);
		if (term.empty())
			continue;

		if (term.find('\"') != string::npos)
		{
			anyString = true;
			values.push_back(StripQuotes(term));
		}
		else
		{
			values.push_back(evaluate(term));
		}
	}

	if (!anyString)
	{
		float total = 0.0f;
		for (const std::any& value : values)
			total += AnyAsFloat(value);
		return total;
	}

	string concatenated;
	for (const std::any& value : values)
		concatenated += AnyAsString(value);

	return concatenated;
}

// Map a method name used in `receiver.method(args)` onto the built-in function
// that implements it, so both spellings behave identically. Returns an empty
// string when the method is unknown, in which case the caller falls through to
// ordinary handling.
string MethodToFunction(const string& method)
{
	if (method == "len" || method == "length" || method == "size") return "strlen";
	if (method == "upper" || method == "toupper") return "strUpper";
	if (method == "lower" || method == "tolower") return "strLower";
	if (method == "contains" || method == "includes") return "strContains";
	if (method == "indexof" || method == "find") return "strIndexOf";
	if (method == "substring" || method == "substr" || method == "slice") return "strSubstring";
	if (method == "replace") return "strReplace";
	if (method == "split") return "strSplit";
	if (method == "trim") return "strTrim";
	if (method == "sqrt") return "sqrt";
	return "";
}

// Re-quote a string so it can be embedded back into an expression as a literal.
// Embedded quotes and backslashes are escaped so the literal round-trips.
string EscapeForEmbedding(const string& s)
{
	string out;
	for (char c : s)
	{
		if (c == '"' || c == '\\')
			out += '\\';
		out += c;
	}
	return out;
}

// Remove the surrounding quotes from a token that has already been recognised
// as a string literal, leaving its contents.
string StripQuotes(const string& s)
{
	string str = trim(s);

	// Concatenation can leave several literals in one token, e.g. "a" + "b" was
	// folded together; strip quotes from each quoted run in turn.
	string result;
	for (size_t i = 0; i < str.size(); i++)
	{
		if (str[i] == '\"' && !isEscaped(str, static_cast<int>(i)))
		{
			size_t close = i + 1;
			while (close < str.size())
			{
				if (str[close] == '\"' && !isEscaped(str, static_cast<int>(close)))
					break;
				close++;
			}

			if (close < str.size())
			{
				result += StringRaw(str.substr(i, close - i + 1));
				i = close;
				continue;
			}
		}
		result += str[i];
	}

	return result;
}

// ---------------------------------------------------------------------------
// Condition evaluation
// ---------------------------------------------------------------------------
// Conditions used to be evaluated by assuming the shape "<operand> <op>
// <operand>" and reading tokens 0, 1 and 2. That silently mis-read anything
// richer: chained comparisons such as `0 < i < 10` compared the wrong operands,
// and logical operators had no meaning at all. The helpers below parse a
// condition properly instead.

// Remove one layer of wrapping parentheses, e.g. "(0 < i)" -> "0 < i".
string StripOuterParens(const string& s)
{
	string str = trim(s);

	while (str.size() >= 2 && str.front() == '(' && str.back() == ')')
	{
		// Only strip when the leading '(' is closed by the final ')', otherwise
		// the parens are not wrapping the whole expression.
		int depth = 0;
		bool wrapsAll = true;
		for (size_t i = 0; i < str.size(); i++)
		{
			if (str[i] == '(')
				depth++;
			else if (str[i] == ')')
			{
				depth--;
				if (depth == 0 && i != str.size() - 1)
				{
					wrapsAll = false;
					break;
				}
			}
		}
		if (!wrapsAll)
			break;
		str = trim(str.substr(1, str.size() - 2));
	}

	return str;
}

// Locate a two-character operator at the top nesting level of `str`.
// Returns string::npos when absent. `from` allows scanning left to right.
size_t FindTopLevelOp(const string& str, const string& op, size_t from)
{
	int depth = 0;
	bool inQuotes = false;

	for (size_t i = from; i < str.size(); i++)
	{
		if (str[i] == '\"' && !isEscaped(str, static_cast<int>(i)))
			inQuotes = !inQuotes;

		if (inQuotes)
			continue;

		if (str[i] == '(')
			depth++;
		else if (str[i] == ')')
			depth--;
		else if (depth == 0 && i + op.size() <= str.size() && str.compare(i, op.size(), op) == 0)
			return i;
	}

	return string::npos;
}

// Split on every top-level occurrence of `op`. Occurrences inside a string
// literal are ignored, so `strSplit("a,b", ",")` keeps its first argument whole
// instead of being cut at the comma inside the quotes.
vector<string> SplitTopLevel(const string& str, const string& op)
{
	vector<string> parts;
	size_t start = 0;

	while (true)
	{
		size_t pos = FindTopLevelOp(str, op, start);
		if (pos == string::npos)
			break;
		parts.push_back(trim(str.substr(start, pos - start)));
		start = pos + op.size();
	}
	parts.push_back(trim(str.substr(start)));

	return parts;
}

// Split a call's argument text on commas that are outside string literals and
// outside nested parentheses, e.g. f("a,b", 2) yields ["\"a,b\"", "2"].
vector<string> SplitCallArguments(const string& args)
{
	vector<string> parts;

	string current;
	int depth = 0;
	bool inQuotes = false;

	for (size_t i = 0; i < args.size(); i++)
	{
		char ch = args[i];

		if (ch == '\"' && !isEscaped(args, static_cast<int>(i)))
			inQuotes = !inQuotes;

		if (!inQuotes)
		{
			if (ch == '(')
				depth++;
			else if (ch == ')')
				depth--;
			else if (ch == ',' && depth == 0)
			{
				parts.push_back(trim(current));
				current.clear();
				continue;
			}
		}

		current += ch;
	}

	if (!trim(current).empty() || !parts.empty())
		parts.push_back(trim(current));

	return parts;
}

// Comparison operators, longest first so that ">=" wins over ">".
const vector<string>& ComparisonOps()
{
	static const vector<string> ops = { "==", "!=", ">=", "<=", ">", "<" };
	return ops;
}

// Truthiness of a value in a boolean context. Non-empty strings other than
// "false" count as true, which matches the leniency of the rest of the
// language, but unlike the old conversion it is not limited to the literal
// string "true".
bool Truthy(const std::any& val)
{
	if (!val.has_value())
		return false;

	try
	{
		return any_cast<bool>(val);
	}
	catch (std::bad_any_cast) {}

	try
	{
		return any_cast<int>(val) != 0;
	}
	catch (std::bad_any_cast) {}

	try
	{
		return any_cast<float>(val) != 0.0f;
	}
	catch (std::bad_any_cast) {}

	try
	{
		string s = toLower(any_cast<string>(val));
		return !s.empty() && s != "false" && s != "0";
	}
	catch (std::bad_any_cast) {}

	return true;
}

// Apply a single comparison operator to two already-evaluated operands.
bool CompareOperands(const std::any& a, const string& op, const std::any& b)
{
	if (op == "==")
		return any_compare(a, b);
	if (op == "!=")
		return !any_compare(a, b);

	// Ordering comparisons work on numbers, and on strings when both sides are
	// strings (so that "apple" < "banana" behaves sensibly).
	bool bothStrings = false;
	try
	{
		any_cast<string>(a);
		any_cast<string>(b);
		bothStrings = true;
	}
	catch (std::bad_any_cast) {}

	if (bothStrings)
	{
		string sa = any_cast<string>(a);
		string sb = any_cast<string>(b);
		if (op == ">=") return sa >= sb;
		if (op == "<=") return sa <= sb;
		if (op == ">")  return sa > sb;
		if (op == "<")  return sa < sb;
		return false;
	}

	float fa = AnyAsFloat(a);
	float fb = AnyAsFloat(b);
	if (op == ">=") return fa >= fb;
	if (op == "<=") return fa <= fb;
	if (op == ">")  return fa > fb;
	if (op == "<")  return fa < fb;
	return false;
}

bool EvalCondition(const string& condition, unordered_map<string, std::any>& variableValues);

// Evaluate a single operand: a string literal, or any expression.
std::any EvalConditionOperand(const string& operand, unordered_map<string, std::any>& variableValues)
{
	string trimmed = trim(operand);

	if (trimmed.size() >= 2 && trimmed.front() == '\"' && trimmed.back() == '\"')
		return string(StringRaw(trimmed));

	if (trimmed.empty())
		return std::any();

	return EvalExpression(trimmed, variableValues);
}

// Evaluate a condition expression, supporting `||`, `&&`, `!`, parentheses and
// chained comparisons (`0 < i < 10`).
bool EvalCondition(const string& condition, unordered_map<string, std::any>& variableValues)
{
	string expr = StripOuterParens(condition);

	if (expr.empty())
		return false;

	// Logical OR: true if any operand is true.
	vector<string> orParts = SplitTopLevel(expr, "||");
	if (orParts.size() > 1)
	{
		for (const string& part : orParts)
			if (EvalCondition(part, variableValues))
				return true;
		return false;
	}

	// Logical AND: false if any operand is false.
	vector<string> andParts = SplitTopLevel(expr, "&&");
	if (andParts.size() > 1)
	{
		for (const string& part : andParts)
			if (!EvalCondition(part, variableValues))
				return false;
		return true;
	}

	// Logical NOT, including the word form.
	if (startsWith(expr, "!") && !startsWith(expr, "!="))
		return !EvalCondition(expr.substr(1), variableValues);
	if (IsKeyword(expr, "not"))
		return !EvalCondition(expr.substr(3), variableValues);

	// Find the first top-level comparison operator.
	size_t opPos = string::npos;
	string op;
	for (const string& candidate : ComparisonOps())
	{
		size_t pos = FindTopLevelOp(expr, candidate);
		if (pos != string::npos)
		{
			opPos = pos;
			op = candidate;
			break;
		}
	}

	// No comparison: the expression is either a parenthesised group or a value
	// used directly as a condition.
	if (opPos == string::npos)
		return Truthy(EvalConditionOperand(expr, variableValues));

	// Split into operands on top-level comparison operators so that chains such
	// as `0 < i < 10` compare each adjacent pair.
	vector<string> operands;
	vector<string> operators;
	string remaining = expr;
	size_t searchFrom = 0;

	while (true)
	{
		size_t pos = string::npos;
		string found;
		for (const string& candidate : ComparisonOps())
		{
			size_t p = FindTopLevelOp(remaining, candidate, searchFrom);
			if (p != string::npos)
			{
				pos = p;
				found = candidate;
				break;
			}
		}

		if (pos == string::npos)
		{
			operands.push_back(trim(remaining.substr(searchFrom)));
			break;
		}

		operands.push_back(trim(remaining.substr(searchFrom, pos - searchFrom)));
		operators.push_back(found);
		searchFrom = pos + found.size();
	}

	if (operands.size() < 2)
		return false;

	// Short-circuit, comparing each adjacent pair in turn.
	std::any previous = EvalConditionOperand(operands[0], variableValues);
	for (size_t i = 0; i < operators.size(); i++)
	{
		std::any current = EvalConditionOperand(operands[i + 1], variableValues);
		if (!CompareOperands(previous, operators[i], current))
			return false;
		previous = current;
	}

	return true;
}

// Legacy three-token comparison, kept for callers that already have the
// operands split apart. Now delegates to the real condition evaluator.
bool BooleanLogic(const string& valA, const string& comparer, const string& valB, unordered_map<string, std::any>& variableValues)
{
	std::any valARealValue;
	std::any valBRealValue;
	if (valA != "")
		valARealValue = EvalExpression(valA, variableValues);
	if (valB != "")
		valBRealValue = EvalExpression(valB, variableValues);
#if DEVELOPER_MESSAGES == true
	InterpreterLog(AnyAsString(valARealValue) + " " + comparer + " " + AnyAsString(valBRealValue) + " : " + AnyAsString(valA) + " " + comparer + " " + AnyAsString(valB) + " : " + to_string(AnyAsString(valARealValue) == AnyAsString(valBRealValue)));
#endif
	if (comparer == "==")
		return any_compare(valARealValue, valBRealValue);
	else if (comparer == "!=")
		return !any_compare(valARealValue, valBRealValue);
	else if (comparer == ">=")
		return AnyAsFloat(valARealValue) >= AnyAsFloat(valBRealValue);
	else if (comparer == "<=")
		return AnyAsFloat(valARealValue) <= AnyAsFloat(valBRealValue);
	else if (comparer == ">")
		return AnyAsFloat(valARealValue) > AnyAsFloat(valBRealValue);
	else if (comparer == "<")
		return AnyAsFloat(valARealValue) < AnyAsFloat(valBRealValue);
	else if (comparer == "")
		return AnyAsBool(valARealValue) == true;
	else
		LogWarning("unrecognized comparer \'" + comparer + "\'");

	return false;
}

int varOperation(const vector<string>& str, unordered_map<string, std::any>& variableValues)
{
	if (IsVar(str.at(0), variableValues))
	{
		// Checks if type is simple, like int or string
		if (any_type(variableValues[str.at(0)]) <= 3)
		{
			if (str.at(1) == "=")
				variableValues[str.at(0)] = EvalExpression(unWrapVec(vector<string>(str.begin() + 2, str.end())), variableValues);
			else if (str.at(1) == "+=")
				variableValues[str.at(0)] = EvalExpression(str.at(0) + "+(" + unWrapVec(vector<string>(str.begin() + 2, str.end())) + ")", variableValues);
			else if (str.at(1) == "-=")
				variableValues[str.at(0)] = AnyAsFloat(variableValues[str.at(0)]) - AnyAsFloat(EvalExpression(unWrapVec(vector<string>(str.begin() + 2, str.end())), variableValues));
			else if (str.at(1) == "*=")
				variableValues[str.at(0)] = AnyAsFloat(variableValues[str.at(0)]) * AnyAsFloat(EvalExpression(unWrapVec(vector<string>(str.begin() + 2, str.end())), variableValues));
			else if (str.at(1) == "/=")
				variableValues[str.at(0)] = AnyAsFloat(variableValues[str.at(0)]) / AnyAsFloat(EvalExpression(unWrapVec(vector<string>(str.begin() + 2, str.end())), variableValues));
			else
				LogWarning("unrecognized operator \'" + str.at(1) + "\'");
		}
#ifdef HOLYZ_GRAPHICS_ENABLED
		// Else it is a Vec2. No other complex class can be operated on it's base form (ex. you can't do: Sprite += Sprite)
		else if (any_type(variableValues[str.at(0)]) == 5)
		{
			std::any otherExpression = EvalExpression(unWrapVec(vector<string>(str.begin() + 2, str.end())), variableValues);
			if (str.at(1) == "=")
				variableValues[str.at(0)] = otherExpression;
			else if (str.at(1) == "+=")
				variableValues[str.at(0)] = AnyAsVec2(variableValues[str.at(0)]) + AnyAsVec2(otherExpression);
			else if (str.at(1) == "-=")
				variableValues[str.at(0)] = AnyAsVec2(variableValues[str.at(0)]) - AnyAsVec2(otherExpression);
			else if (str.at(1) == "*=")
				variableValues[str.at(0)] = AnyAsVec2(variableValues[str.at(0)]) * AnyAsFloat(otherExpression);
			else if (str.at(1) == "/=")
				variableValues[str.at(0)] = AnyAsVec2(variableValues[str.at(0)]) / AnyAsFloat(otherExpression);
			else
				LogWarning("unrecognized operator \'" + str.at(1) + "\'");
		}
#endif
		return 0;
	}
	else if (IsVar(str.at(0), globalVariableValues))
	{
		// Checks if type is simple, like int or string
		if (any_type(globalVariableValues[str.at(0)]) <= 3)
		{
			if (str.at(1) == "=")
				globalVariableValues[str.at(0)] = EvalExpression(unWrapVec(vector<string>(str.begin() + 2, str.end())), variableValues);
			else if (str.at(1) == "+=")
				globalVariableValues[str.at(0)] = EvalExpression(str.at(0) + "+(" + unWrapVec(vector<string>(str.begin() + 2, str.end())) + ")", variableValues);
			else if (str.at(1) == "-=")
				globalVariableValues[str.at(0)] = AnyAsFloat(globalVariableValues[str.at(0)]) - AnyAsFloat(EvalExpression(unWrapVec(vector<string>(str.begin() + 2, str.end())), variableValues));
			else if (str.at(1) == "*=")
				globalVariableValues[str.at(0)] = AnyAsFloat(globalVariableValues[str.at(0)]) * AnyAsFloat(EvalExpression(unWrapVec(vector<string>(str.begin() + 2, str.end())), variableValues));
			else if (str.at(1) == "/=")
				globalVariableValues[str.at(0)] = AnyAsFloat(globalVariableValues[str.at(0)]) / AnyAsFloat(EvalExpression(unWrapVec(vector<string>(str.begin() + 2, str.end())), variableValues));
			else
				LogWarning("unrecognized operator \'" + str.at(1) + "\'");
		}
#ifdef HOLYZ_GRAPHICS_ENABLED
		// Else it is a Vec2. No other complex class can be operated on it's base form (ex. you can't do: Sprite += Sprite)
		else if (any_type(globalVariableValues[str.at(0)]) == 5)
		{
			std::any otherExpression = EvalExpression(unWrapVec(vector<string>(str.begin() + 2, str.end())), variableValues);
			if (str.at(1) == "=")
				globalVariableValues[str.at(0)] = otherExpression;
			else if (str.at(1) == "+=")
				globalVariableValues[str.at(0)] = AnyAsVec2(globalVariableValues[str.at(0)]) + AnyAsVec2(otherExpression);
			else if (str.at(1) == "-=")
				globalVariableValues[str.at(0)] = AnyAsVec2(globalVariableValues[str.at(0)]) - AnyAsVec2(otherExpression);
			else if (str.at(1) == "*=")
				globalVariableValues[str.at(0)] = AnyAsVec2(globalVariableValues[str.at(0)]) * AnyAsFloat(otherExpression);
			else if (str.at(1) == "/=")
				globalVariableValues[str.at(0)] = AnyAsVec2(globalVariableValues[str.at(0)]) / AnyAsFloat(otherExpression);
			else
				LogWarning("unrecognized operator \'" + str.at(1) + "\'");
		}
#endif
		return 0;
	}
	LogWarning("uninitialized variable or typo in \'" + str.at(0) + "\'");
	return 1;
}

// Holy C type conversion functions
std::any ExecuteHolyCFunction(const string& functionName, const vector<std::any>& args)
{
	if (functionName == "ToInt")
		return AnyAsInt(args.at(0));
	else if (functionName == "ToFloat")
		return AnyAsFloat(args.at(0));
	else if (functionName == "ToStr")
		return AnyAsStringEx(args.at(0));
	else if (functionName == "ToBool")
		return AnyAsBool(args.at(0));
	else if (functionName == "typeof" || functionName == "TypeOf")
	{
		// Runtime type checking - returns the type of a value as a string
		if (args.empty())
			return "null";
		return any_type_name(args.at(0));
	}
	else if (functionName == "typecheck" || functionName == "TypeCheck")
	{
		// Runtime type checking - returns true if value matches expected type
		if (args.size() < 2)
			return false;
		string expectedType = AnyAsString(args.at(0));
		string actualType = any_type_name(args.at(1));
		return actualType == expectedType;
	}
	else if (functionName == "istype" || functionName == "IsType")
	{
		// Alias for typecheck
		if (args.size() < 2)
			return false;
		string expectedType = AnyAsString(args.at(0));
		string actualType = any_type_name(args.at(1));
		return actualType == expectedType;
	}
	else if (functionName == "malloc" || functionName == "Malloc")
	{
		// Dynamic memory allocation
		if (args.empty())
			return nullType;
		Pointer ptr = globalMemoryHeap.allocate(args.at(0));
		return ptr;
	}
	else if (functionName == "free" || functionName == "Free")
	{
		// Free allocated memory
		if (args.empty())
			return nullType;
		try {
			Pointer ptr = any_cast<Pointer>(args.at(0));
			globalMemoryHeap.deallocate(ptr);
			return true;
		}
		catch (std::bad_any_cast) {
			LogWarning("free() requires a pointer argument");
			return false;
		}
	}
	else if (functionName == "addressof" || functionName == "AddressOf" || functionName == "ptr")
	{
		// Get address of a variable (reference/pointer)
		// This creates a pointer to the variable
		if (args.empty())
			return nullType;
		// Allocate in heap to create a persistent reference
		Pointer ptr = globalMemoryHeap.allocate(args.at(0));
		return ptr;
	}
	else if (functionName == "deref" || functionName == "Deref" || functionName == "dereference")
	{
		// Dereference a pointer to get its value
		if (args.empty())
			return nullType;
		try {
			Pointer ptr = any_cast<Pointer>(args.at(0));
			return globalMemoryHeap.dereference(ptr);
		}
		catch (std::bad_any_cast) {
			LogWarning("deref() requires a pointer argument");
			return nullType;
		}
	}
	else if (functionName == "setvalue" || functionName == "SetValue")
	{
		// Set value at pointer address
		if (args.size() < 2)
			return nullType;
		try {
			Pointer ptr = any_cast<Pointer>(args.at(0));
			globalMemoryHeap.write(ptr, args.at(1));
			return true;
		}
		catch (std::bad_any_cast) {
			LogWarning("setvalue() requires a pointer and value argument");
			return false;
		}
	}
	else if (functionName == "send" || functionName == "Send")
	{
		// Message passing - send a message to an object
		// Usage: send(object, "methodName", arg1, arg2, ...)
		if (args.size() < 2)
			return nullType;
		try {
			ClassInstance obj = any_cast<ClassInstance>(args.at(0));
			string methodName = AnyAsString(args.at(1));
			
			// Collect remaining arguments for the method
			vector<std::any> methodArgs;
			for (size_t i = 2; i < args.size(); i++) {
				methodArgs.push_back(args.at(i));
			}
			
			// Look up method in class definition
			if (globalClassDefinitions.find(obj.className) != globalClassDefinitions.end()) {
				ClassDefinition& classDef = globalClassDefinitions[obj.className];
				for (auto& method : classDef.methods) {
					if (method.name == methodName) {
						// Execute the method with proper context
						ClassInstance* oldThisContext = currentThisContext;
						currentThisContext = &obj;
						
						try {
							unordered_map<string, std::any> methodVariables;
							// Set up method parameters
							for (size_t i = 0; i < method.parameters.size() && i < methodArgs.size(); i++) {
								methodVariables[method.parameters[i]] = methodArgs[i];
							}
							
							// Execute method body
							for (size_t lineIdx = 1; lineIdx < method.body.size(); lineIdx++) {
								int line = lineIdx;
								ProcessLine(method.body, line, methodVariables);
							}
						}
						catch (const std::exception& e) {
							LogWarning("Error executing method: " + string(e.what()));
						}
						
						currentThisContext = oldThisContext;
						return true;
					}
				}
				LogWarning("Method '" + methodName + "' not found in class '" + obj.className + "'");
				return false;
			}
			return false;
		}
		catch (std::bad_any_cast) {
			LogWarning("send() requires an object as first argument");
			return false;
		}
	}
	else if (functionName == "hasmethod" || functionName == "HasMethod")
	{
		// Check if object has a method
		if (args.size() < 2)
			return false;
		try {
			ClassInstance obj = any_cast<ClassInstance>(args.at(0));
			string methodName = AnyAsString(args.at(1));
			
			if (globalClassDefinitions.find(obj.className) != globalClassDefinitions.end()) {
				ClassDefinition& classDef = globalClassDefinitions[obj.className];
				for (auto& method : classDef.methods) {
					if (method.name == methodName) {
						return true;
					}
				}
			}
			return false;
		}
		catch (std::bad_any_cast) {
			return false;
		}
	}
	else if (functionName == "getmethod" || functionName == "GetMethod")
	{
		// Get method reference/info from object
		if (args.size() < 2)
			return nullType;
		try {
			ClassInstance obj = any_cast<ClassInstance>(args.at(0));
			string methodName = AnyAsString(args.at(1));
			
			if (globalClassDefinitions.find(obj.className) != globalClassDefinitions.end()) {
				ClassDefinition& classDef = globalClassDefinitions[obj.className];
				for (auto& method : classDef.methods) {
					if (method.name == methodName) {
						// Return method name (in a real system, would return method reference)
						return methodName;
					}
				}
			}
			return nullType;
		}
		catch (std::bad_any_cast) {
			return nullType;
		}
	}
	// Rust-like Result operations
	else if (functionName == "Ok")
	{
		// Create a successful Result: Ok(value)
		if (args.empty())
			return ResultValue();
		return ResultValue(args.at(0));
	}
	else if (functionName == "Err")
	{
		// Create an error Result: Err(error_message, error_type)
		if (args.empty())
			return ResultValue(string("Unknown error"), string("Error"));
		string errorMsg = AnyAsString(args.at(0));
		string errorType = (args.size() > 1) ? AnyAsString(args.at(1)) : "Error";
		return ResultValue(errorMsg, errorType);
	}
	else if (functionName == "isOk" || functionName == "IsOk")
	{
		// Check if Result is Ok
		if (args.empty())
			return false;
		try {
			ResultValue res = any_cast<ResultValue>(args.at(0));
			return res.isOk;
		}
		catch (std::bad_any_cast) {
			return false;
		}
	}
	else if (functionName == "isErr" || functionName == "IsErr")
	{
		// Check if Result is Err
		if (args.empty())
			return true;
		try {
			ResultValue res = any_cast<ResultValue>(args.at(0));
			return !res.isOk;
		}
		catch (std::bad_any_cast) {
			return false;
		}
	}
	else if (functionName == "unwrap" || functionName == "Unwrap")
	{
		// Unwrap Result - panics if Err
		if (args.empty())
			return nullType;
		try {
			ResultValue res = any_cast<ResultValue>(args.at(0));
			if (!res.isOk) {
				LogWarning("Unwrap called on Err: " + res.error);
				return nullType;
			}
			return res.value;
		}
		catch (std::bad_any_cast) {
			return nullType;
		}
	}
	else if (functionName == "expect" || functionName == "Expect")
	{
		// Unwrap with custom panic message
		if (args.empty())
			return nullType;
		try {
			ResultValue res = any_cast<ResultValue>(args.at(0));
			if (!res.isOk) {
				string msg = (args.size() > 1) ? AnyAsString(args.at(1)) : res.error;
				LogWarning("Expect failed: " + msg);
				return nullType;
			}
			return res.value;
		}
		catch (std::bad_any_cast) {
			return nullType;
		}
	}
	else if (functionName == "unwrapOr" || functionName == "UnwrapOr")
	{
		// Unwrap Result with default value
		if (args.empty())
			return nullType;
		try {
			ResultValue res = any_cast<ResultValue>(args.at(0));
			if (!res.isOk && args.size() > 1) {
				return args.at(1);  // Return default value
			}
			return res.isOk ? res.value : nullType;
		}
		catch (std::bad_any_cast) {
			return (args.size() > 1) ? args.at(1) : nullType;
		}
	}
	// Rust-like Option operations
	else if (functionName == "Some")
	{
		// Create an Option with a value: Some(value)
		if (args.empty())
			return OptionValue::None();
		return OptionValue::Some(args.at(0));
	}
	else if (functionName == "None")
	{
		// Create an empty Option: None
		return OptionValue::None();
	}
	else if (functionName == "isSome" || functionName == "IsSome")
	{
		// Check if Option is Some
		if (args.empty())
			return false;
		try {
			OptionValue opt = any_cast<OptionValue>(args.at(0));
			return opt.isSome;
		}
		catch (std::bad_any_cast) {
			return false;
		}
	}
	else if (functionName == "isNone" || functionName == "IsNone")
	{
		// Check if Option is None
		if (args.empty())
			return true;
		try {
			OptionValue opt = any_cast<OptionValue>(args.at(0));
			return !opt.isSome;
		}
		catch (std::bad_any_cast) {
			return true;
		}
	}
	else
	{
		LogWarning("Holy C function '" + functionName + "' does not exist.");
		return nullType;
	}
}

std::any ProcessLine(const vector<vector<string>>& words, int& lineNum, unordered_map<string, std::any>& variableValues)
{
	// A blank line, or a line index past the end, carries no statement. This
	// guard matters because block bodies include the brace lines, and running
	// off the end of a block would otherwise be undefined behaviour.
	if (lineNum < 0 || lineNum >= static_cast<int>(words.size()))
		return nullType;
	if (words.at(lineNum).empty())
		return nullType;

	// The `print` statement is a keyword, not a function, so it is handled here
	// before expression evaluation. `printl` is *not* treated as a keyword: it
	// is a real builtin function, and matching it case-insensitively here would
	// swallow every `Printl(...)` call.
	{
		const string& firstToken = words.at(lineNum).at(0);

		// `print` is always a keyword. `printl` is a keyword only in the
		// space-separated form (`printl "x"`); the call form `Printl("x")` must
		// still resolve as a function call.
		bool isPrintKeyword = toLower(firstToken) == "print";
		bool isPrintlKeyword = (firstToken == "printl" || firstToken == "Printl")
			&& count(firstToken, '(') == 0;

		if (isPrintKeyword || isPrintlKeyword)
		{
			// `print <expr>` puts the expression in the following tokens, while
			// `print(<expr>)` keeps it attached to the keyword. Both forms are
			// accepted, and a parenthesised expression keeps its own parentheses.
			string rest;
			if (count(firstToken, '(') > 0)
			{
				// `print(expr)`: the call is attached to the keyword, so take
				// the text inside its parentheses.
				string whole = trim(unWrapVec(words.at(lineNum)));
				size_t open = whole.find('(');

				string args;
				size_t end;
				if (ExtractCallArguments(whole, open, args, end))
					rest = trim(args);
				else
					rest = trim(whole.substr(open + 1));
			}
			else
			{
				rest = trim(unWrapVec(vector<string>(words.at(lineNum).begin() + 1, words.at(lineNum).end())));
			}

			if (!rest.empty())
			{
				// A bare literal such as `print "hello"` is stored with its
				// quotes intact, so unwrap it before printing.
				string trimmed = trim(rest);
				if (trimmed.size() >= 2 && trimmed.front() == '\"' && trimmed.back() == '\"'
					&& count(trimmed, '\"') == 2)
					cout << StringRaw(trimmed) << endl;
				else
					cout << AnyAsString(EvalExpression(rest, variableValues)) << endl;
			}

			return nullType;
		}
	}

	// In Holy C mode a bare string literal is a print statement. The line is
	// rejoined first so that literals containing spaces are recognised, and a
	// trailing semicolon is accepted as an optional statement terminator.
	if (holyCMode)
	{
		string literalLine = trim(unWrapVec(words.at(lineNum)));
		if (endsWith(literalLine, ";"))
			literalLine = trim(literalLine.substr(0, literalLine.length() - 1));

		if (literalLine.length() >= 2 && startsWith(literalLine, "\"") && endsWith(literalLine, "\"")
			&& count(literalLine, '"') == 2)
		{
			cout << StringRaw(literalLine) << endl;
			return nullType;
		}
	}

	// #holyc pragma. Normally consumed during the declaration pass, but a
	// pragma inside a function body still reaches here, so honour both states.
	if (IsKeyword(words.at(lineNum).at(0), "#holyc") && words.at(lineNum).size() > 1)
	{
		if (IsKeyword(words.at(lineNum).at(1), "on"))
			holyCMode = true;
		else if (IsKeyword(words.at(lineNum).at(1), "off"))
			holyCMode = false;
		else
			LogWarning("'#holyc' requires an argument of 'on' or 'off'");
		return nullType;
	}

	// In Holy C mode a semicolon terminates a statement. Trailing semicolons are
	// already stripped during tokenisation (see parseHolyZ) so that no copy of
	// the tokenised program is needed here.

	// Check if it is a function return
	else if (IsKeyword(words.at(lineNum).at(0), "return"))
		return EvalExpression(unWrapVec(vector<string>(words.at(lineNum).begin() + 1, words.at(lineNum).end())), variableValues);

	// Check if it is ZS Builtin function call
	else if (startsWith(words.at(lineNum).at(0), "ZS."))
		return EvalExpression(unWrapVec(words.at(lineNum)), variableValues);

	// Check if it is function call
	else if (IsCallable(split(words.at(lineNum).at(0), '(')[0]))
	{
		// start -> FuncCall(0, x, OtherFunc(a))
		// changeto -> 0, x, OtherFunc(a)
		string insideFunArgs = betweenChars(unWrapVec(words.at(lineNum)), '(', ')');
		vector<string> argList = splitNoOverlap(insideFunArgs, ',', '(', ')');
#if DEVELOPER_MESSAGES == true
		cout << unWrapVec(argList) << endl;
		printVarValues(argList, variableValues);
#endif
		vector<std::any> funcArgs = VarValues(argList, variableValues);
		ExecuteFunction(split(words.at(lineNum).at(0), '(')[0], funcArgs);
		return nullType;
	}

	// Check if it is a SplitThread call
	else if (startsWith(words.at(lineNum).at(0), "SplitThread"))
	{
		vector<string> lineContents = words.at(lineNum);
		cout << "New Thread: " << words.at(lineNum).at(0) << endl;
		//lineContents.at(0) = betweenChars(lineContents.at(0), '(', ')');

		//cout << "debug: " << lineContents.at(0) << endl;

		//if (betweenChars(lineContents.at(0), '(', ')') == "")
		//	std::thread thread_obj(ExecuteFunction, trim(split(lineContents.at(0), '(')[0]), vector<std::any>());
		//else
		//	std::thread thread_obj(ExecuteFunction, trim(split(lineContents.at(0), '(')[0]), VarValues(split(RMParenthesis("(" + split(unWrapVec(rangeInVec(lineContents, 0, (int)lineContents.size() - 2)), '(')[1]), ','), variableValues));
		return nullType;
	}

	// Check if global variable declaration
	else if (IsKeyword(words.at(lineNum).at(0), "global"))
	{
		try
		{
			globalVariableValues[words.at(lineNum).at(2)] = EvalExpression(unWrapVec(slice(words.at(lineNum), 4, -1)), variableValues);
		}
		catch (const std::exception&)
		{
			LogCriticalError("Error at line: " + to_string(lineNum) + ", " + unWrapVec(words.at(lineNum)) + ", couldn't initialize variable.");
		}
		return nullType;
	}

	// `let name = value` declares an immutable binding and `mut name = value`
	// (or `var`) a mutable one. Assigning to a `let` afterwards is reported as
	// an error rather than silently allowed, which is what makes the two forms
	// worth distinguishing.
	else if (IsKeyword(words.at(lineNum).at(0), "let")
		|| IsKeyword(words.at(lineNum).at(0), "mut")
		|| IsKeyword(words.at(lineNum).at(0), "var"))
	{
		if (words.at(lineNum).size() < 2)
		{
			LogWarning("expected a variable name after '" + words.at(lineNum).at(0) + "'");
			return nullType;
		}

		string bindingName = words.at(lineNum).at(1);
		bool isMutable = !IsKeyword(words.at(lineNum).at(0), "let");

		string bindingValue = words.at(lineNum).size() > 2
			? trim(unWrapVec(vector<string>(words.at(lineNum).begin() + 2, words.at(lineNum).end())))
			: string();

		// `let x = 5` and `let x 5` are both accepted.
		if (!bindingValue.empty() && bindingValue[0] == '=')
			bindingValue = trim(bindingValue.substr(1));

		variableValues[bindingName] = bindingValue.empty()
			? nullType
			: EvalExpression(bindingValue, variableValues);

		immutableVariables[bindingName] = !isMutable;
		return nullType;
	}

	// Iterate through all types to see if line inits or
	// re-inits a variable then store it with it's value
	else if (countInVector(types, words.at(lineNum).at(0)) > 0)
	{
		// Parse "<type> <name> = <value>" by locating the '=' rather than
		// assuming the value always starts at token 3. A declaration such as
		// `string f = "a.txt"` previously had its value dropped because the
		// fixed index did not line up with the actual token stream.
		if (words.at(lineNum).size() < 2)
		{
			LogWarning("expected a variable name after '" + words.at(lineNum).at(0) + "'");
			return nullType;
		}

		string varName = words.at(lineNum).at(1);

		// A bare type name such as `array files` declares without a value.
		if (words.at(lineNum).size() < 3 || words.at(lineNum).at(2) != "=")
		{
			variableValues[varName] = nullType;
			return nullType;
		}

		string valueText = unWrapVec(vector<string>(words.at(lineNum).begin() + 3, words.at(lineNum).end()));

		try
		{
			variableValues[varName] = EvalExpression(valueText, variableValues);
		}
		catch (const std::exception&)
		{
			LogWarning("could not initialize '" + varName + "' from: " + valueText);
		}
		return nullType;
	}

	// Check existing variables: If matches, then it means
	// the variables value is getting changed with an operator
	else if (count(words.at(lineNum).at(0), '.') == 0 && (IsVar(words.at(lineNum).at(0), variableValues) || IsVar(words.at(lineNum).at(0), globalVariableValues)))
	{
		// A `let` binding cannot be reassigned.
		string target = words.at(lineNum).at(0);
		auto immutable = immutableVariables.find(target);
		if (immutable != immutableVariables.end() && immutable->second)
		{
			LogWarning("'" + target + "' was declared with 'let' and cannot be modified");
			return nullType;
		}

		// Evaluates what the operator (ex. '=', '+=') does to the value on the left by the value on the right
		varOperation(vector<string>(words.at(lineNum).begin(), words.at(lineNum).end()), variableValues);
		return nullType;
	}

	// First assignment to a plain name, e.g. the `i = 0` in a `for` loop's
	// initialiser. Previously only names that already existed were assignable,
	// so such a statement was reported as a typo and the variable was never
	// created.
	else if (count(words.at(lineNum).at(0), '.') == 0
		&& words.at(lineNum).size() >= 3
		&& words.at(lineNum).at(1) == "="
		&& !IsLanguageKeyword(words.at(lineNum).at(0)))
	{
		string target = words.at(lineNum).at(0);
		string valueText = unWrapVec(vector<string>(words.at(lineNum).begin() + 2, words.at(lineNum).end()));

		// A `let` binding cannot be reassigned, even on its first assignment
		// through this path.
		auto immutable = immutableVariables.find(target);
		if (immutable != immutableVariables.end() && immutable->second)
		{
			LogWarning("'" + target + "' was declared with 'let' and cannot be modified");
			return nullType;
		}

		// An undeclared name inside a function is local; at top level it is
		// global, which matches how the rest of the language scopes names.
		std::any assigned = EvalExpression(valueText, variableValues);
		if (IsVar(target, globalVariableValues) && !IsVar(target, variableValues))
			globalVariableValues[target] = assigned;
		else
			variableValues[target] = assigned;
		return nullType;
	}

	// Check existing variables: To see if accessing class sub component
	else if (count(words.at(lineNum).at(0), '.') > 0 && IsVar(split(words.at(lineNum).at(0), '.')[0], variableValues) || IsVar(split(words.at(lineNum).at(0), '.')[0], globalVariableValues))
	{
		if (IsVar(split(words.at(lineNum).at(0), '.')[0], variableValues))
			variableValues[split(words.at(lineNum).at(0), '.')[0]] = EditClassSubComponent(variableValues[split(words.at(lineNum).at(0), '.')[0]], words.at(lineNum).at(1), EvalExpression(unWrapVec(vector<string>(words.at(lineNum).begin() + 2, words.at(lineNum).end())), variableValues), split(words.at(lineNum).at(0), '.')[1]);
		else if (IsVar(split(words.at(lineNum).at(0), '.')[0], globalVariableValues))
			globalVariableValues[split(words.at(lineNum).at(0), '.')[0]] = EditClassSubComponent(globalVariableValues[split(words.at(lineNum).at(0), '.')[0]], words.at(lineNum).at(1), EvalExpression(unWrapVec(vector<string>(words.at(lineNum).begin() + 2, words.at(lineNum).end())), variableValues), split(words.at(lineNum).at(0), '.')[1]);
		return nullType;
	}

	// If declaring a while loop, loop until false
	else if (IsKeyword(words.at(lineNum).at(0), "while"))
	{
		vector<vector<string>> whileContents;

		// Gather the condition text, stopping at an opening brace if one sits on
		// the same line as the keyword.
		int numOfBrackets = 0;
		string whileCondition;
		for (int w = 1; w < (int)words.at(lineNum).size(); w++) {
			if (count(words.at(lineNum).at(w), '{') == 0)
			{
				whileCondition += (whileCondition.empty() ? "" : " ") + words.at(lineNum)[w];
			}
			else
			{
				string after = replace(words.at(lineNum).at(w), "{", "");
				if (after.find('}') != string::npos)
				{
					// A one-line while body is rejected: the body is not a
					// separate block, so it cannot be iterated on repeat
					// visits and would otherwise loop on a partial body.
					LogWarning("a 'while' body must be written on its own lines:\n    while <cond>\n    {\n        ...\n    }");
					return nullType;
				}
				whileCondition += (whileCondition.empty() ? "" : " ") + trim(after);
				numOfBrackets = 1;
				break;
			}
		}

		// If the statement is already false, don't bother gathering the contents
		if (EvalCondition(whileCondition, variableValues) == false) {
			lineNum++;
			while (lineNum < (int)words.size())
			{
				numOfBrackets += countInVector(words.at(lineNum), "{") - countInVector(words.at(lineNum), "}");
				if (numOfBrackets == 0)
					break;
				lineNum++;
			}
			return nullType;
		}

		// Gather the contents
		lineNum++;
		while (lineNum < (int)words.size())
		{
			numOfBrackets += countInVector(words.at(lineNum), "{") - countInVector(words.at(lineNum), "}");
			if (numOfBrackets == 0)
				break;
			whileContents.push_back(words.at(lineNum));
			lineNum++;
		}

		//whileContents = removeTabsWdArry(whileContents, 1);

		// Loop while true
		while (EvalCondition(whileCondition, variableValues))
		{
			//Iterate through all lines in while loop
			for (int lineNum = 0; lineNum < (int)whileContents.size(); lineNum++)
			{
				if (whileContents.at(lineNum).at(0) == "continue")
					break; // Stops iterating through lines and return to beginning
				if (whileContents.at(lineNum).at(0) == "break")
					return nullType; // Stops iterating through lines and leave while loop
				std::any returnVal = ProcessLine(whileContents, lineNum, variableValues);
				if (returnVal.has_value()) {
					try
					{
						BREAK t = any_cast<BREAK>(returnVal);
						return nullType;
					}
					catch (std::bad_any_cast)
					{
						return returnVal;
					}
				}
			}
		}
		return nullType;
	}

	// `for <init>; <cond>; <step> { ... }` runs the init once, then repeats the
	// body while the condition holds, applying the step after each pass. A
	// three-clause loop is required so that the iteration variable always
	// advances; a bare `for x in y` form is not supported.
	else if (IsKeyword(words.at(lineNum).at(0), "for"))
	{
		// Split the header into its three clauses on top-level semicolons.
		string header = trim(unWrapVec(words.at(lineNum)));

		// Drop a trailing opening brace, which only delimits the body.
		size_t bracePos = indexInStr(header, '{');
		if (bracePos >= 0)
			header = trim(header.substr(0, bracePos));

		// The header's own tokens still carry the brace, so the body search
		// below must be seeded with it; recompute depth from the raw line.
		vector<string> clauses = splitNoOverlap(header.substr(3), ';', '(', ')');
		if (clauses.size() < 3)
		{
			LogWarning("a 'for' loop needs three clauses: for <init>; <condition>; <step>");
			return nullType;
		}

		string initClause = trim(clauses.at(0));
		string condClause = trim(clauses.at(1));
		string stepClause = trim(clauses.at(2));

		// The body is gathered by the generic block walk below; run the loop by
		// first executing the initialiser as if it were a statement.
		if (!initClause.empty())
		{
			vector<string> initTokens = TokenizeStatement(initClause);
			if (!initTokens.empty())
			{
				int initLine = 0;
				ProcessLine(vector<vector<string>>{ initTokens }, initLine, variableValues);
			}
		}

		// Gather the body. The opening brace is usually on the line after the
		// header, so the walk starts at depth 1 (inside the block) and stops
		// when the matching close brace brings the depth back to 0.
		vector<vector<string>> forContents;
		int scan = lineNum + 1;
		int blockDepth = 1;

		// If the header itself carries the opening brace, do not count it
		// twice.
		if (countInVector(words.at(lineNum), "{") > 0)
			blockDepth = 0;

		while (scan < (int)words.size() && blockDepth > 0)
		{
			blockDepth += countInVector(words.at(scan), "{") - countInVector(words.at(scan), "}");
			if (blockDepth > 0)
				forContents.push_back(words.at(scan));
			scan++;
		}
		lineNum = scan - 1;

		// Identify the variable the step updates, so that a step which does not
		// change it can be detected instead of looping forever.
		string stepVariable = trim(split(stepClause, '=')[0]);

		string beforeStep = AnyAsString(GetVariableValue(stepVariable, variableValues));

		while (EvalCondition(condClause, variableValues))
		{
			bool shouldStop = false;

			for (int l = 0; l < (int)forContents.size(); l++)
			{
				if (forContents.at(l).at(0) == "break")
				{
					shouldStop = true;
					break;
				}
				if (forContents.at(l).at(0) == "continue")
					break;

				std::any returnVal = ProcessLine(forContents, l, variableValues);
				if (returnVal.has_value())
					return returnVal;
			}

			if (shouldStop)
				break;

			if (!stepClause.empty())
			{
				vector<string> stepTokens = TokenizeStatement(stepClause);
				if (!stepTokens.empty())
				{
					int stepLine = 0;
					ProcessLine(vector<vector<string>>{ stepTokens }, stepLine, variableValues);
				}
			}

			// If the step did not change the loop variable the condition can
			// never become false, so stop rather than spin forever.
			string afterStep = AnyAsString(GetVariableValue(stepVariable, variableValues));
			if (!stepClause.empty() && afterStep == beforeStep)
			{
				LogWarning("'for' loop did not change '" + stepVariable + "'; stopping to avoid an endless loop");
				break;
			}
			beforeStep = afterStep;
		}

		return nullType;
	}

	// If declaring an if statement, only execute if true
	else if (IsKeyword(words.at(lineNum).at(0), "if"))
	{
		// Collect the tokens that make up the condition, stopping at an opening
		// brace if one appears on the same line as the keyword.
		string ifCondition;
		int numOfBrackets = 0;
		int sameLineBodyStart = -1;
		for (int w = 1; w < (int)words.at(lineNum).size(); w++) {
			if (count(words.at(lineNum).at(w), '{') == 0)
			{
				ifCondition += (ifCondition.empty() ? "" : " ") + words.at(lineNum)[w];
			}
			else
			{
				// The opening brace was found. If a matching close brace also
				// appears later on this line the body is a single-line block
				// (`if x { doThing() }`); otherwise the body is the lines that
				// follow.
				string after = replace(words.at(lineNum).at(w), "{", "");

				bool closesOnThisLine = after.find('}') != string::npos;
				for (int scan = w + 1; !closesOnThisLine && scan < (int)words.at(lineNum).size(); scan++)
					if (count(words.at(lineNum).at(scan), '}') > 0)
						closesOnThisLine = true;

				if (closesOnThisLine)
				{
					sameLineBodyStart = w;
				}
				else
				{
					ifCondition += (ifCondition.empty() ? "" : " ") + trim(after);
					numOfBrackets = 1;
				}
				break;
			}
		}

		// Gather the block that follows whether or not the condition holds, so
		// that a matching `else` can still be located and run.
		vector<vector<string>> ifContents;

		// A block written entirely on one line is captured from the remainder
		// of this line; otherwise the body is the following lines up to the
		// matching close brace.
		if (sameLineBodyStart >= 0)
		{
			// sameLineBodyStart is the index of the opening brace, so the body
			// begins at the token after it.
			vector<string> bodyTokens;
			bool closed = false;
			for (size_t w = static_cast<size_t>(sameLineBodyStart) + 1; w < words.at(lineNum).size(); w++)
			{
				string token = words.at(lineNum).at(w);
				if (token.find('}') != string::npos)
				{
					token = token.substr(0, token.find('}'));
					closed = true;
				}
				if (trim(token) != "")
					bodyTokens.push_back(trim(token));
				if (closed)
					break;
			}
			if (!bodyTokens.empty())
			{
				// Drop a token that is only the closing brace, and split the
				// remainder on ';' so `if x { a(); b() }` runs both calls.
				vector<vector<string>> statements;
				vector<string> current;
				for (const string& token : bodyTokens)
				{
					string piece = token;
					if (piece == "}")
						continue;

					if (!piece.empty() && piece.back() == ';')
						piece = trim(piece.substr(0, piece.length() - 1));

					if (piece == "}")
						continue;

					if (trim(piece) != "")
						current.push_back(piece);

					if (!token.empty() && token.back() == ';')
					{
						if (!current.empty())
							statements.push_back(current);
						current.clear();
					}
				}
				if (!current.empty())
					statements.push_back(current);

				for (const vector<string>& statement : statements)
					ifContents.push_back(statement);
			}
		}
		else
		{
			lineNum++;
			while (lineNum < (int)words.size())
			{
				numOfBrackets += countInVector(words.at(lineNum), "{") - countInVector(words.at(lineNum), "}");
				if (numOfBrackets == 0)
					break;
				ifContents.push_back(words.at(lineNum));
				lineNum++;
			}
		}

		if (EvalCondition(ifCondition, variableValues))
		{
			for (int l = 0; l < (int)ifContents.size(); l++)
			{
				if (ifContents.at(l).at(0) == "break")
					return breakReOp; // Stops iterating through lines and leaves the loop
				std::any returnVal = ProcessLine(ifContents, l, variableValues);
				if (returnVal.has_value())
					return returnVal;
			}
			return nullType;
		}

		// Condition was false: handle `else` and `else if`.
		if (lineNum >= (int)words.size() || !IsKeyword(words[lineNum].at(0), "else"))
			return nullType;

		// The `else` token is consumed here; a trailing `if` is re-dispatched
		// through ProcessLine, which is what makes `else if` chains work.
		string elseTail = trim(unWrapVec(vector<string>(words[lineNum].begin() + 1, words[lineNum].end())));

		if (startsWith(toLower(elseTail), "if"))
		{
			// Rewrite `else if <cond>` as a standalone `if <cond>` header, then
			// copy through the block that follows it. `words` is const, so the
			// nested statement is evaluated as a local token program; `lineNum`
			// is then advanced past every line the nested statement consumed.
			vector<string> header;
			for (const string& token : split(elseTail, ' '))
				if (token != "")
					header.push_back(token);

			// Work out where the nested block starts and ends.
			int depth = 0;
			for (size_t w = 1; w < header.size(); w++)
				if (count(header[w], '{') != 0)
					depth = 1;

			vector<vector<string>> nestedProgram;
			nestedProgram.push_back(header);

			int scan = lineNum + 1;
			while (scan < (int)words.size())
			{
				int delta = countInVector(words[scan], "{") - countInVector(words[scan], "}");
				if (depth == 0 && delta <= 0)
					break; // header already accounted for the whole block
				depth += delta;
				nestedProgram.push_back(words[scan]);
				scan++;
			}

			int nestedLine = 0;
			std::any nestedResult = ProcessLine(nestedProgram, nestedLine, variableValues);
			lineNum = scan - 1;
			return nestedResult.has_value() ? nestedResult : nullType;
		}

		// Plain `else`: gather and run the block.
		vector<vector<string>> elseContents;
		int elseBrackets = 0;
		for (int w = 1; w < (int)words.at(lineNum).size(); w++) {
			if (count(words.at(lineNum).at(w), '{') != 0)
			{
				elseBrackets = 1;
				break;
			}
		}

		lineNum++;
		while (lineNum < (int)words.size())
		{
			elseBrackets += countInVector(words.at(lineNum), "{") - countInVector(words.at(lineNum), "}");
			if (elseBrackets == 0)
				break;
			elseContents.push_back(words.at(lineNum));
			lineNum++;
		}

		for (int l = 0; l < (int)elseContents.size(); l++)
		{
			std::any returnVal = ProcessLine(elseContents, l, variableValues);
			if (returnVal.has_value())
				return returnVal;
		}

		return nullType;
	}
	return nullType;
}

std::any ExecuteFunction(const string& functionName, const vector<std::any>& inputVarVals)
{
	// Get contents of function from global function map. The lookup is
	// case-insensitive to match IsFunction(), so `printl(...)` finds `Printl`.
	std::vector<std::vector<std::string>> words;
	{
		auto exact = functionValues.find(functionName);
		if (exact != functionValues.end())
		{
			words = exact->second;
		}
		else
		{
			for (const auto& entry : functionValues)
			{
				if (toLower(entry.first) == toLower(functionName))
				{
					words = entry.second;
					break;
				}
			}
		}
	}

	unordered_map<string, std::any> variableValues = {};

	std::vector<std::string> funcArgs = words.at(0);
	// Set function variables equal to whatever inputs were provided
	for (int i = 0; i < (int)inputVarVals.size(); i++)
	{
		if (i < funcArgs.size())
		{
			variableValues[funcArgs[i]] = inputVarVals[i];
#if DEVELOPER_MESSAGES == true
			cout << "in " << functionName + "  " << funcArgs[i] << " == " << AnyAsString(inputVarVals[i]) << endl;
#endif
		}
	}

	//Iterate through all lines in function
	for (int lineNum = 1; lineNum < (int)words.size(); lineNum++)
	{
		try
		{
			std::any returnVal = ProcessLine(words, lineNum, variableValues);
			if (returnVal.has_value())
				return returnVal;
		}
		catch (const std::exception& e)
		{
			// A failing statement is reported and the function continues. This
			// used to call LogCriticalError(), which exits the process, so a
			// single bad line silently truncated the rest of the program.
			LogWarning("in " + functionName + ", line " + to_string(lineNum)
				+ " (" + unWrapVec(words.at(lineNum)) + "): " + e.what());
		}
	}
	return nullType;
}

// REPL (Read-Eval-Print Loop) for shell mode
void RunREPL()
{
	cout << "Holy Z Interactive Shell (Holy C Enhanced)" << endl;
	cout << "Type 'exit' to quit, '#holyc on' to enable Holy C mode" << endl;
	cout << ">>> ";
	
	string input;
	unordered_map<string, std::any> replVariables;
	
	while (getline(cin, input))
	{
		if (input == "exit" || input == "quit")
			break;
			
		if (trim(input).empty())
		{
			cout << ">>> ";
			continue;
		}
		
		try
		{
			// Handle pragma directives
			if (startsWith(trim(input), "#holyc"))
			{
				if (input.find("on") != string::npos)
				{
					holyCMode = true;
					cout << "Holy C mode enabled" << endl;
				}
				else if (input.find("off") != string::npos)
				{
					holyCMode = false;
					cout << "Holy C mode disabled" << endl;
				}
			}
			// Handle expressions and statements
			else
			{
				// Try to evaluate as expression first
				std::any result = EvalExpression(input, replVariables);
				if (result.has_value())
				{
					string resultStr = AnyAsString(result);
					if (!resultStr.empty() && resultStr != "0")
						cout << resultStr << endl;
				}
			}
		}
		catch (const std::exception& e)
		{
			cout << "Error: " << e.what() << endl;
		}
		catch (...)
		{
			cout << "Unknown error occurred" << endl;
		}
		
		cout << ">>> ";
	}
}

// Parse a function's parameter list into bare parameter names. A parameter may
// be written as `a`, `int a`, or `int a = 5`; only the name is returned, since
// the interpreter binds values positionally. The declared types are kept
// separately so a parameter can be given a default.
vector<string> ParseParameterList(const string& args)
{
	vector<string> names;

	if (trim(args).empty())
		return names;

	for (const string& rawParam : splitNoOverlap(args, ',', '(', ')'))
	{
		string param = trim(rawParam);
		if (param.empty())
			continue;

		// Drop any default value: only the name matters for binding.
		size_t equals = param.find('=');
		if (equals != string::npos)
			param = trim(param.substr(0, equals));

		// A typed parameter is "<type> <name>"; take the last word.
		vector<string> words = TokenizeStatement(param);
		if (words.empty())
			continue;

		names.push_back(words.back());
	}

	return names;
}

int parseHolyZ(string script)
{
	//script = replace(script, "    ", "\t"); // Replace spaces with tabs (not really required, and will break purposefull whitespace in strings etc.)

	// Split the script by newline, signifying a line ending
	vector<string> beforeProcessLines = split(script, '\n');
	vector<string> lines;
	// Tracks whether Holy C syntax is active for each retained line. This has to
	// be resolved before tokenisation because it changes how a line is split
	// (trailing semicolons are dropped), and the '#holyc' pragma is only
	// processed later, while scanning declarations.
	vector<bool> holycPerLine;
	{
		bool mode = false;
		for (int i = 0; i < (int)beforeProcessLines.size(); i++)
		{
			string raw = trim(beforeProcessLines.at(i));
			if (raw == "" || startsWith(raw, "//"))
				continue;

			if (startsWith(toLower(raw), "#holyc"))
			{
				// Evaluate the pragma now, before the line is tokenised, and
				// record the resulting mode on the interpreter's global flag so
				// that statements inside function bodies see it too.
				size_t space = raw.find(' ');
				if (space != string::npos)
				{
					string arg = toLower(trim(raw.substr(space + 1)));
					if (arg == "on")
						mode = holyCMode = true;
					else if (arg == "off")
						mode = holyCMode = false;
					else
						LogWarning("'#holyc' requires an argument of 'on' or 'off'");
				}
				else
					LogWarning("'#holyc' requires an argument of 'on' or 'off'");
				continue; // pragmas are not statements
			}

			lines.push_back(raw);
			holycPerLine.push_back(mode);
		}
	}
#if DEVELOPER_MESSAGES
	InterpreterLog("Contents:\n");
#endif
	vector<vector<string>> words;
	for (int i = 0; i < (int)lines.size(); i++) // Then split said lines into indiviual words
	{
		string line = lines.at(i);

		// In Holy C mode a trailing semicolon terminates a statement and is not
		// itself a token. Only strip it when it is outside a string literal.
		if (holycPerLine.at(i) && endsWith(line, ";") && count(line, '"') % 2 == 0)
			line = trim(line.substr(0, line.length() - 1));

		if (line == "")
			continue;

		// Split on whitespace, but never inside a string literal. Splitting
		// blindly on spaces tore literals such as "hello world" into two
		// tokens, which then confused quote matching and dropped the value.
		vector<string> tokens = TokenizeStatement(line);

		if (tokens.empty())
			continue;

		words.push_back(tokens);
#if DEVELOPER_MESSAGES
		cout << unWrapVec(words.at(i)) << endl;
#endif
	}

#if DEVELOPER_MESSAGES
	InterpreterLog("Gather variables & functions...");
#endif
	// Go through entire script and iterate through all types to see if line is a variable
	// or function declaration, then store it with it's value
	for (int lineNum = 0; lineNum < (int)words.size(); lineNum++)
	{
		//Checks if it is function
		if (IsKeyword(words.at(lineNum).at(0), "func"))
		{
			vector<vector<string>> functionContents;

			string functName = split(words.at(lineNum).at(1), '(')[0];
#if DEVELOPER_MESSAGES == true
			InterpreterLog("Load script function " + functName + "...");
#endif

			//string args = "";
			//if (indexInStr(unWrapVec(words.at(lineNum)), ')') - indexInStr(unWrapVec(words.at(lineNum)), '(') > 1)
			//	for (int w = 0; w < (int)words.at(lineNum).size(); w++) // Get all words from the instantiation line: these are the args
			//	{
			//		if (count(words.at(lineNum).at(w), '{') == 0)
			//			args += replace(replace(words.at(lineNum).at(w), "(", " "), ")", "");
			//	}
			string args = betweenChars(unWrapVec(words.at(lineNum)), '(', ')');

			// Parse the parameter list properly. The previous code simply removed
			// spaces and split on commas, so `func f(int a, int b)` produced the
			// parameters "inta" and "intb": the type was glued to the name and
			// the argument binding silently fell apart.
			functionContents.push_back(ParseParameterList(args));


			int numOfBrackets = countInVector(words.at(lineNum), "{") - countInVector(words.at(lineNum), "}");
			// Gather the contents
			lineNum++;
			while (lineNum < (int)words.size())
			{
				numOfBrackets += countInVector(words.at(lineNum), "{") - countInVector(words.at(lineNum), "}");
				if (numOfBrackets == 0)
					break;
				functionContents.push_back(words.at(lineNum));
				//cout << functName << "<" << args << ">" << endl;
				lineNum++;
			}
			
			functionValues[functName] = functionContents;
		}
		else if (toLower(words.at(lineNum).at(0)) == "class")
		{
			string className = words.at(lineNum).at(1);
			ClassDefinition classDef(className);
			
			// Parse class body for methods and attributes
			int numOfBrackets = countInVector(words.at(lineNum), "{") - countInVector(words.at(lineNum), "}");
			lineNum++;
			vector<vector<string>> classBodyLines;
			
			while (lineNum < (int)words.size() && numOfBrackets > 0)
			{
				numOfBrackets += countInVector(words.at(lineNum), "{") - countInVector(words.at(lineNum), "}");
				if (numOfBrackets > 0) {
					classBodyLines.push_back(words.at(lineNum));
				}
				lineNum++;
			}
			
			// Parse methods and attributes from class body
			for (size_t i = 0; i < classBodyLines.size(); i++) {
				if (classBodyLines[i].size() > 0) {
					// Check if this is a method (contains parentheses)
					string firstWord = unWrapVec(classBodyLines[i]);
					bool isMethod = false;
					vector<string> methodParams;
					string methodName;
					
					for (const auto& word : classBodyLines[i]) {
						if (word.find('(') != string::npos && word.find(')') != string::npos) {
							isMethod = true;
							// Extract method name and parameters
							methodName = word.substr(0, word.find('('));
							string paramStr = betweenChars(word, '(', ')');
							if (!paramStr.empty()) {
								methodParams = split(paramStr, ',');
							}
							break;
						}
					}
					
					if (isMethod && !methodName.empty()) {
						// Collect method body
						vector<vector<string>> methodBody;
						methodBody.push_back(classBodyLines[i]);
						i++;
						int methodBrackets = countInVector(classBodyLines[i-1], "{") - countInVector(classBodyLines[i-1], "}");
						
						while (i < classBodyLines.size() && methodBrackets > 0) {
							methodBrackets += countInVector(classBodyLines[i], "{") - countInVector(classBodyLines[i], "}");
							methodBody.push_back(classBodyLines[i]);
							i++;
						}
						i--; // Adjust for loop increment
						
						ClassMethod method(methodName, methodParams, methodBody);
						classDef.methods.push_back(method);
					} else {
						// This is likely an attribute
						if (classBodyLines[i].size() >= 2) {
							string attrType = classBodyLines[i].at(0);
							string attrName = classBodyLines[i].at(1);
							if (attrName.back() == ';') {
								attrName.pop_back();
							}
							ClassAttribute attr(attrName, attrType);
							classDef.attributes.push_back(attr);
						}
					}
				}
			}
			
			globalClassDefinitions[className] = classDef;
#if DEVELOPER_MESSAGES == true
			InterpreterLog("Load script class " + className + "...");
#endif
		}
		else
		{
			if (IsKeyword(words.at(lineNum).at(0), "include"))
			{
				// Save and clear the collected top-level statements so that an
				// included file's statements are not merged into the including
				// script's top level (which would run them twice).
				vector<vector<string>> savedTopLevel;
				savedTopLevel.swap(globalTopLevelStatements);

				string scriptPath = StringRaw(words.at(lineNum).at(1));
				string scriptTextContents;
#if DEVELOPER_MESSAGES == true
				InterpreterLog("Including from " + words.at(lineNum).at(1) + "...");
#endif
				// If the included file could not be read, say so rather than
				// parsing an empty string silently.
				if (!ReadFileContents(scriptPath, scriptTextContents))
					LogWarning("could not read included file '" + scriptPath + "'");

				parseHolyZ(scriptTextContents);

				// Restore the including script's top level; the included file's
				// own top-level statements are intentionally discarded.
				globalTopLevelStatements.swap(savedTopLevel);
			}


			else if (IsKeyword(words.at(lineNum).at(0), "string")) {
				// Kept as a statement rather than evaluated here: a top-level
				// declaration may refer to a value produced by an earlier
				// statement, which eager evaluation would not allow.
				globalTopLevelStatements.push_back(words.at(lineNum));
			}

			// Iterate through all types to see if line inits or
			// re-inits a variable then store it with it's value
			else if (countInVector(types, trim(words.at(lineNum).at(0))) > 0
				|| IsKeyword(words.at(lineNum).at(0), "let")
				|| IsKeyword(words.at(lineNum).at(0), "mut")
				|| IsKeyword(words.at(lineNum).at(0), "var"))
			{
				globalTopLevelStatements.push_back(words.at(lineNum));
			}
			//			else if (words.at(lineNum).at(0) == "int") {
			//				globalVariableValues[words.at(lineNum).at(1)] = stoi(words.at(lineNum).at(3));
			//#if DEVELOPER_MESSAGES == true
			//				InterpreterLog("Load script variable " + words.at(lineNum).at(1) + "...");
			//#endif
			//			}
			//			else if (words.at(lineNum).at(0) == "float") {
			//				globalVariableValues[words.at(lineNum).at(1)] = stof(words.at(lineNum).at(3));
			//#if DEVELOPER_MESSAGES == true
			//				InterpreterLog("Load script variable " + words.at(lineNum).at(1) + "...");
			//#endif
			//			}
			//			else if (words.at(lineNum).at(0) == "bool") {
			//				globalVariableValues[words.at(lineNum).at(1)] = stob(words.at(lineNum).at(3));
			//#if DEVELOPER_MESSAGES == true
			//				InterpreterLog("Load script variable " + words.at(lineNum).at(1) + "...");
			//#endif
			//			}
			else
			{
				// Not a declaration, so it is a top-level statement. A block
				// statement (`if` / `while` / `for`) may span several lines, so
				// its whole body is collected here; otherwise the body would be
				// pushed as unrelated statements and the block would never run.
				if (IsKeyword(words.at(lineNum).at(0), "if")
					|| IsKeyword(words.at(lineNum).at(0), "while")
					|| IsKeyword(words.at(lineNum).at(0), "for"))
				{
					globalTopLevelStatements.push_back(words.at(lineNum));

					// Seed the depth from the header line itself: a `for` header
					// may carry its own opening brace.
					int blockDepth = countInVector(words.at(lineNum), "{") - countInVector(words.at(lineNum), "}");
					int scan = lineNum + 1;
					while (scan < (int)words.size() && blockDepth > 0)
					{
						globalTopLevelStatements.push_back(words.at(scan));
						blockDepth += countInVector(words.at(scan), "{") - countInVector(words.at(scan), "}");
						scan++;
					}
					lineNum = scan - 1;
				}
				else
				{
					// These are kept so a script without a Main() can still be run
					// top to bottom; previously they were reported as bogus types
					// and silently discarded, so such scripts did nothing at all.
					globalTopLevelStatements.push_back(words.at(lineNum));
				}
			}
		}
	}

	return 0;
}
// Read an entire file into a string. Returns false if the file cannot be read.
bool ReadFileContents(const string& path, string& outContents)
{
	ifstream file(path, ios::binary);
	if (!file.is_open())
		return false;

	stringstream buffer;
	buffer << file.rdbuf();
	outContents = buffer.str();
	return true;
}

// Entry point. Loads the builtin standard library, then either starts the
// interactive shell or runs the script named on the command line.
int main(int argc, char* argv[])
{
	PrintColored(NAMEVERSION, blackFGColor, whiteBGColor, false);
	cout << endl << endl;

	// The builtin library defines Print, Printl, Sin, Clamp, the Holy C
	// conversion helpers, etc. It must be loaded before any user script so
	// that those functions resolve.
	parseHolyZ(ZSContents);

	// --shell / -s starts the interactive REPL instead of running a script.
	if (argc > 1)
	{
		string firstArg = argv[1];
		if (firstArg == "--shell" || firstArg == "-s")
		{
			shellMode = true;
			RunREPL();
			return 0;
		}
	}

	// No script supplied: fall back to the REPL rather than exiting silently.
	if (argc < 2)
	{
		RunREPL();
		return 0;
	}

	string scriptPath = argv[1];
	string scriptContents;
	if (!ReadFileContents(scriptPath, scriptContents))
	{
		cerr << "Error: could not open script '" << scriptPath << "'" << endl;
		return 1;
	}

	// Resolve relative asset paths (sprites, includes) against the script's
	// own directory rather than the interpreter's working directory.
	string projectDirectory = ".";
	size_t lastSlash = scriptPath.find_last_of("/\\");
	if (lastSlash != string::npos)
		projectDirectory = scriptPath.substr(0, lastSlash);
#if WINDOWS
	SetCurrentDirectory(projectDirectory.c_str());
#else
	if (chdir(projectDirectory.c_str()) != 0)
		LogWarning("could not change directory to '" + projectDirectory + "'");
#endif

	// Parse the user script, then hand control to its entry point.
	parseHolyZ(scriptContents);

	try
	{
		if (IsFunction("Main"))
		{
			ExecuteFunction("Main", vector<std::any>{});
		}
		else if (!globalTopLevelStatements.empty())
		{
			// No Main(), so this is a top-level script: run its statements in
			// order against the global scope.
			for (int i = 0; i < (int)globalTopLevelStatements.size(); i++)
				ProcessLine(globalTopLevelStatements, i, globalVariableValues);
		}
		else
		{
			LogWarning("nothing to run in '" + scriptPath + "': no 'Main' function and no top-level statements.");
			return 1;
		}
	}
	catch (const std::exception& e)
	{
		LogWarning(string("unhandled error while running script: ") + e.what());
		return 1;
	}

	return 0;
}
