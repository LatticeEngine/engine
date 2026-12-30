// The DLL that DynamicLibraryTests.cpp loads.

// extern "C": without it, the compiler adds the types to the name, and nobody finds "add".
extern "C" __declspec(dllexport) int add(int a, int b)
{
	return a + b;
}

// A variable of the DLL: it starts again at 0 each time the DLL is loaded.
extern "C" __declspec(dllexport) int countCalls()
{
	static int calls = 0;
	return ++calls;
}
