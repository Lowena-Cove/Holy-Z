
#ifndef ANYOPS_H
#define ANYOPS_H

#include <any>
#include <string>
#include <vector>
#include <sstream>
#include <iomanip>
#include <cmath>

// Forward declarations
class ClassInstance;
class ResultValue;
class OptionValue;
#ifdef HOLYZ_GRAPHICS_ENABLED
class Vec2;
class Sprite;
class Text;
#endif

using std::any_cast;
using namespace std;

int LogWarning(const string& warningText);
int any_type(const std::any& val);
bool any_compare(const std::any& a, const std::any& b);
string any_type_name(const std::any& val);
// Defined in builtin.h, where ResultValue and OptionValue are complete.
string AnyAsStringEx(const std::any& val);

// Gets if any is NullType
bool any_null(const std::any& val)
{
	return !val.has_value();
}

// Will convert type 'any' val to a bool
bool AnyAsBool(const std::any& val)
{
	if (any_null(val))
		return false;

	if (val.type() == typeid(bool))      return any_cast<bool>(val);
	if (val.type() == typeid(int))       return any_cast<int>(val) != 0;
	if (val.type() == typeid(long long)) return any_cast<long long>(val) != 0;
	if (val.type() == typeid(float))     return any_cast<float>(val) != 0.0f;
	if (val.type() == typeid(double))    return any_cast<double>(val) != 0.0;
	if (val.type() == typeid(string))
	{
		string s = toLower(any_cast<string>(val));
		return !s.empty() && s != "false" && s != "0";
	}

	LogWarning("invalid conversion from " + any_type_name(val) + " to type 'bool'");
	return false;
}

// Format a float for display: drops trailing zeros and never emits scientific
// notation for ordinary magnitudes, so 3.5 prints as "3.5" rather than the
// "3.500000" that to_string() produces.
string FormatFloat(float value)
{
	if (isnan(value))
		return "NaN";
	if (isinf(value))
		return value > 0 ? "Infinity" : "-Infinity";

	ostringstream out;
	out << setprecision(9) << value;

	string result = out.str();

	// Trim trailing zeros, but keep at least one digit after a decimal point.
	size_t dot = result.find('.');
	if (dot != string::npos)
	{
		size_t last = result.find_last_not_of('0');
		if (last == dot)
			result = result.substr(0, dot + 2); // e.g. "5." -> "5.0"
		else if (last != string::npos)
			result = result.substr(0, last + 1);
	}

	return result;
}

// Format a 64-bit integer. Byte counts and similar values exceed the range of
// the language's 32-bit int, so 64-bit results need their own path rather than
// being truncated on the way in.
string FormatLongLong(long long value)
{
	return to_string(value);
}

// Will convert type 'any' val to a string. Tries each supported runtime type in
// turn; an unrecognised value yields "" and a warning rather than throwing.
string AnyAsString(const std::any& val)
{
	if (any_null(val))
		return "";

	if (val.type() == typeid(string))     return any_cast<string>(val);
	if (val.type() == typeid(int))        return to_string(any_cast<int>(val));
	if (val.type() == typeid(long long))  return FormatLongLong(any_cast<long long>(val));
	if (val.type() == typeid(float))      return FormatFloat(any_cast<float>(val));
	if (val.type() == typeid(double))     return FormatFloat(static_cast<float>(any_cast<double>(val)));
	if (val.type() == typeid(bool))       return any_cast<bool>(val) ? "true" : "false";

	// Result, Option and class instances have no primitive form here; their
	// readable representations are supplied by AnyAsStringEx in builtin.h,
	// which is able to see the complete types. Trying it here keeps `+`
	// concatenation of these values working without a warning.
	return AnyAsStringEx(val);
}

// Will convert type 'any' val to a float.
float AnyAsFloat(const std::any& val)
{
	if (any_null(val))
		return 0.0f;

	if (val.type() == typeid(float))     return any_cast<float>(val);
	if (val.type() == typeid(double))    return static_cast<float>(any_cast<double>(val));
	if (val.type() == typeid(int))       return static_cast<float>(any_cast<int>(val));
	if (val.type() == typeid(long long)) return static_cast<float>(any_cast<long long>(val));
	if (val.type() == typeid(bool))      return any_cast<bool>(val) ? 1.0f : 0.0f;
	if (val.type() == typeid(string))
	{
		const string& s = any_cast<string>(val);
		try { return stof(s); }
		catch (const std::exception&) {}
	}

	LogWarning("invalid conversion from " + any_type_name(val) + " to type 'float'");
	return 0.0f;
}

// Will convert type 'any' val to an integer.
int AnyAsInt(const std::any& val)
{
	if (any_null(val))
		return 0;

	if (val.type() == typeid(int))       return any_cast<int>(val);
	if (val.type() == typeid(long long)) return static_cast<int>(any_cast<long long>(val));
	if (val.type() == typeid(float))     return static_cast<int>(any_cast<float>(val));
	if (val.type() == typeid(double))    return static_cast<int>(any_cast<double>(val));
	if (val.type() == typeid(bool))      return any_cast<bool>(val) ? 1 : 0;
	if (val.type() == typeid(string))
	{
		const string& s = any_cast<string>(val);
		try { return stoi(s); }
		catch (const std::exception&) {}
	}

	LogWarning("invalid conversion from " + any_type_name(val) + " to type 'int'");
	return 0;
}

#ifdef HOLYZ_GRAPHICS_ENABLED
// Will get type 'any' val to a Vec2
Vec2 AnyAsVec2(const std::any& val)
{
	if (any_null(val))
		return Vec2(0, 0);
	try // Try converting to Vec2
	{
		return any_cast<Vec2>(val);
	}
	catch (std::bad_any_cast)
	{
		try // Try converting to float then Vec2
		{
			return Vec2(any_cast<float>(val), any_cast<float>(val));
		}
		catch (std::bad_any_cast)
		{
			try // Try converting to int then Vec2
			{
				return Vec2(any_cast<int>(val), any_cast<int>(val));
			}
			catch (std::bad_any_cast) // Does not convert, return
			{
				LogWarning("invalid conversion from " + to_string(any_type(val)) + " to type \'Vec2\'");
				return Vec2(0, 0);
			}
		}
	}
}
#endif // HOLYZ_GRAPHICS_ENABLED

// Will get type 'any' val to a ClassInstance
ClassInstance AnyAsClassInstance(const std::any& val);

// Gets type of 'any' val
// 0 -> int;  1 -> float;  2 -> bool;  3 -> string;  4 -> Sprite; 5 -> Vec2; 6 -> Text; 7 -> ClassInstance;
int any_type(const std::any& val);

// Gets type of 'any' val as string for runtime type checking
string any_type_name(const std::any& val);

#endif
