# Voice

[Lua API](../README.md#openstarbound-compatible-extensions) · [Modding guide](../../modding.md)

The `voice` table is available to client scripts and client UI panes, including the voice settings menu. It is not available in server scripts. Speakers are identified by connection ID; the local speaker is the local player.

---

#### `String[]` voice.devices()

Returns the names of available audio input devices. Returns an empty array when audio input is not initialized.

---

#### `JsonObject` voice.getSettings()

Returns the current voice settings as an object with `enabled`, `deviceName` (or `nil`), `inputEnabled`, `threshold`, `inputVolume`, `outputVolume`, `inputMode` (`"PushToTalk"` or `"VoiceActivity"`), `channelMode` (`"Mono"` or `"Stereo"`), `loopback`, and `version`.

---

#### `void` voice.mergeSettings(`JsonObject` settings)

Applies the provided settings object. Keys that are omitted keep their current values. Invalid values raise an error. Changes are scheduled to be saved to configuration.

---

#### `void` voice.setSpeakerMuted(`integer` speakerId, `bool` muted)

Sets whether the speaker is muted. An unknown speaker id raises an error.

---

#### `bool` voice.speakerMuted(`integer` speakerId)

Returns whether the speaker is muted. An unknown speaker id raises an error.

---

#### `void` voice.setSpeakerVolume(`integer` speakerId, `number` volume)

Sets the speaker's volume multiplier. An unknown speaker id raises an error.

---

#### `number` voice.speakerVolume(`integer` speakerId)

Returns the speaker's volume multiplier. An unknown speaker id raises an error.

---

#### `Vec2F` voice.speakerPosition(`integer` speakerId)

Returns the speaker's world position. An unknown speaker id raises an error.

---

#### `JsonObject` voice.speaker([`integer` speakerId])

Returns the speaker object for `speakerId`, or for the local speaker when the argument is omitted. The object contains `speakerId`, `entityId`, `name`, `playing`, `muted`, `decibels`, `smoothDecibels`, and `position`. An unknown speaker id raises an error.

---

#### `JsonObject[]` voice.speakers([`boolean` onlyPlaying])

Returns speaker objects ordered by last play time, then by speaker id. When `onlyPlaying` is omitted or `true`, only currently playing speakers are returned; pass `false` to include every speaker.
