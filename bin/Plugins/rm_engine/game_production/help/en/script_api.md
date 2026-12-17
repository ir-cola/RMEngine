# Script API (RM.h)

The base header for writing game logic in C++. Every script includes it.

The text below is the comment at the top of the header `RM.h`, shown as it is (the same text Visual Studio shows when you hover over a name).

On an entity with two or more components of the same type, the `n` of `Get<T>(n)` and `Remove<T>(n)` is "which one of that type" (from 0). It changes when you reorder the components in the inspector or remove an earlier one.

<?sdk RM.h?>
