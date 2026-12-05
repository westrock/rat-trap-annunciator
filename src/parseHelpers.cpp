#include "parseHelpers.h"

//-------------------------------------------------------------
// The parseLong function attempts to convert a string to a long integer, storing the result in the provided pointer.
// It returns true if the conversion is successful and valid, and false if the input string is empty, contains invalid
// characters, or results in an overflow or underflow.
//-------------------------------------------------------------
bool parseLong(const char *str, long *result)
{
    char *endptr;

    // Check for empty string
    if (!str || *str == '\0')
    {
        return false;
    }

    errno = 0;
    *result = strtol(str, &endptr, 10);

    // Check for conversion errors
    if (errno == ERANGE)
    {
        return false; // Overflow or underflow
    }

    // Check if any conversion occurred
    if (endptr == str)
    {
        return false; // No digits found
    }

    // Check for trailing garbage (only allow whitespace/null after number)
    // Note: *endptr == '\0' ensures no trailing letters/digits
    if (*endptr != '\0')
    {
        return false; // Trailing garbage found
    }

    return true;
}

//-------------------------------------------------------------
// The parseFloat function attempts to convert a string to a float, storing the result in the provided pointer.
// It returns true if the conversion is successful and valid, and false if the input string is empty, contains
// invalid characters, or results in an overflow or underflow.
//-------------------------------------------------------------
bool parseFloat(const char *str, float *result)
{
    char *endptr;

    // Check for empty string
    if (!str || *str == '\0')
    {
        return false;
    }

    errno = 0;
    *result = strtof(str, &endptr);

    // Check for overflow/underflow
    if (errno == ERANGE)
    {
        return false;
    }

    // Check if any conversion occurred
    if (endptr == str)
    {
        return false;
    }

    // Check for trailing garbage
    if (*endptr != '\0')
    {
        return false;
    }

    return true;
}
