# object

[JSON reference](../README.md#openstarbound-compatible-extensions) · [Modding guide](../../modding.md)

## Orientation timing

A finite non-positive `animationCycle` holds the first frame with the timer
at zero. Static objects do not need a positive substitute duration.

## `bool` retainObjectParametersInItem
If true, the object's itemDrop keeps any parameters set on the object. On Asterbound servers, this can be set through object parameters; retail Starbound only allows it in the object's file.
