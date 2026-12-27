# CommandProcessor

[Lua API](README.md#base-api) · [Modding guide](../modding.md)

The command processor has a single binding for performing admin checks, available on the *CommandProcessor* table.

Use `/asterhelp` to list the bundled server script commands and `/help` for general command help.

Server scripts in `commandProcessorScripts` can define `command(commandName, connectionId, args)`.
Return `nil` or omit the return value to leave a command unhandled. If no handler claims it,
the server reports the unknown command and suggests `/help`. Return `""` to handle a command
silently. Other synchronous results, including `false`, `0` and the string `"nil"`, are displayed.

---

#### `String` CommandProcessor.adminCheck(`ConnectionId` connectionId, `String` actionDescription)

Checks whether the specified connection ID is authorized to perform admin actions and returns `nil` if authorization is successful. If unauthorized, returns a `String` error message to display to the client requesting the action, which may include the specified action description, such as "Insufficient privileges to do the time warp again."
