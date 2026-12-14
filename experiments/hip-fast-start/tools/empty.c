// A program that does nothing. Linked against one library with -Wl,--no-as-needed, it measures
// what loading that library costs a process: see build_tools.sh (load_none, load_hsa, load_hip,
// load_comgr).
int main() { return 0; }
