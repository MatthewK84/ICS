from google.protobuf import descriptor as _descriptor
from google.protobuf import message as _message
from typing import ClassVar as _ClassVar, Optional as _Optional

DESCRIPTOR: _descriptor.FileDescriptor

class StatusRequest(_message.Message):
    __slots__ = ()
    def __init__(self) -> None: ...

class TrackRequest(_message.Message):
    __slots__ = ()
    def __init__(self) -> None: ...

class StopRequest(_message.Message):
    __slots__ = ()
    def __init__(self) -> None: ...

class ParkRequest(_message.Message):
    __slots__ = ()
    def __init__(self) -> None: ...

class TrackResponse(_message.Message):
    __slots__ = ("accepted", "error")
    ACCEPTED_FIELD_NUMBER: _ClassVar[int]
    ERROR_FIELD_NUMBER: _ClassVar[int]
    accepted: bool
    error: str
    def __init__(self, accepted: _Optional[bool] = ..., error: _Optional[str] = ...) -> None: ...

class StopResponse(_message.Message):
    __slots__ = ("accepted", "error")
    ACCEPTED_FIELD_NUMBER: _ClassVar[int]
    ERROR_FIELD_NUMBER: _ClassVar[int]
    accepted: bool
    error: str
    def __init__(self, accepted: _Optional[bool] = ..., error: _Optional[str] = ...) -> None: ...

class ParkResponse(_message.Message):
    __slots__ = ("accepted", "error")
    ACCEPTED_FIELD_NUMBER: _ClassVar[int]
    ERROR_FIELD_NUMBER: _ClassVar[int]
    accepted: bool
    error: str
    def __init__(self, accepted: _Optional[bool] = ..., error: _Optional[str] = ...) -> None: ...

class StatusResponse(_message.Message):
    __slots__ = ("station_id", "mode", "tracker_mode", "slewing", "interlock_ready", "interlock_active", "sun_fault", "loop_fault", "frames", "detections", "given_reports")
    STATION_ID_FIELD_NUMBER: _ClassVar[int]
    MODE_FIELD_NUMBER: _ClassVar[int]
    TRACKER_MODE_FIELD_NUMBER: _ClassVar[int]
    SLEWING_FIELD_NUMBER: _ClassVar[int]
    INTERLOCK_READY_FIELD_NUMBER: _ClassVar[int]
    INTERLOCK_ACTIVE_FIELD_NUMBER: _ClassVar[int]
    SUN_FAULT_FIELD_NUMBER: _ClassVar[int]
    LOOP_FAULT_FIELD_NUMBER: _ClassVar[int]
    FRAMES_FIELD_NUMBER: _ClassVar[int]
    DETECTIONS_FIELD_NUMBER: _ClassVar[int]
    GIVEN_REPORTS_FIELD_NUMBER: _ClassVar[int]
    station_id: str
    mode: str
    tracker_mode: str
    slewing: bool
    interlock_ready: bool
    interlock_active: bool
    sun_fault: str
    loop_fault: str
    frames: int
    detections: int
    given_reports: int
    def __init__(self, station_id: _Optional[str] = ..., mode: _Optional[str] = ..., tracker_mode: _Optional[str] = ..., slewing: _Optional[bool] = ..., interlock_ready: _Optional[bool] = ..., interlock_active: _Optional[bool] = ..., sun_fault: _Optional[str] = ..., loop_fault: _Optional[str] = ..., frames: _Optional[int] = ..., detections: _Optional[int] = ..., given_reports: _Optional[int] = ...) -> None: ...
