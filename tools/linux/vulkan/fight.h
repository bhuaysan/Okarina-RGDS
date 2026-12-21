#pragma once
// 20261221-024458. The last VBlank precedes the recording's stop request.
enum {
  FightFirst = 7501,
  FightLast = 16935,
  FightRecords = FightLast - FightFirst + 1
};
