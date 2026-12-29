from pathlib import Path
import re

here = Path(__file__).resolve().parent
repo = here.parent / 'atrium-desktop'
display = (repo / 'native/tests/display_settings.cpp').read_text(encoding='utf-8-sig')

def extract(start, end):
    begin = display.index(start)
    return display[begin : display.index(end, begin)].strip()

# Keep the repository's production-backed --normalize implementation verbatim;
# only omit the unrelated gtest registration and initialization.
normalizer = '\n\n'.join((
    '// Generated from native/tests/display_settings.cpp for the gtest-free offline check.',
    '#include "settings.h"\n#include <winrt/Windows.Data.Json.h>\n#include <winrt/Windows.Foundation.Collections.h>\n#include <winrt/Windows.Foundation.h>\n#include <iostream>\n#include <string_view>\n\nusing namespace atrium;\nnamespace {',
    extract('bool NormalizerRequire(', 'void CheckClockAndBadgeSettings('),
    extract('std::wstring Utf8ToWide(', 'StackWindow MakeStackWin('),
    '} // namespace\n\nint main()\n{\n    winrt::init_apartment();\n    return RunNormalizer() ? 0 : 1;\n}\n',
))
(here / 'settings-normalizer.cpp').write_text(normalizer, encoding='utf-8')

# Exercise the real tray selectors and settings parser. The old six cases use
# the pre-integration assert runner; add the current regression cases to that runner.
tray = (repo / 'native/build/tray-p0-check/review-tray-tests.cpp').read_text(encoding='utf-8-sig')
tray = '#include "settings.h"\n#include <winrt/base.h>\n' + tray
source = (repo / 'native/tests/tray_pin_identity.cpp').read_text(encoding='utf-8-sig')
new_tests = source[source.index('TEST(TrayPinIdentity, GuidPinRequires'):source.index('TEST(TrayPinIdentity, UniqueApplication')]
new_tests = re.sub(r'TEST\(TrayPinIdentity, (\w+)\)', r'void \1()', new_tests)
def to_assert(match):
    kind, expression = match.group(1, 2)
    if kind == 'EQ':
        left, right = expression.rsplit(', ', 1)
        expression = f'({left}) == ({right})'
    elif kind == 'FALSE':
        expression = f'!({expression})'
    return f'assert({expression});'
new_tests = re.sub(r'(?:ASSERT|EXPECT)_(EQ|TRUE|FALSE)\((.*?)\);', to_assert, new_tests, flags=re.S)
tray = tray.replace('} // namespace', new_tests + '\n} // namespace', 1)
tray = tray.replace('int main() {', 'int main() {\n    winrt::init_apartment();\n    GuidPinRequiresTheSameExplorerRegistrationAfterNotSent();\n    PinWithoutGuidAlsoRequiresTheSameRegistrationAfterNotSent();\n    PresentMalformedGuidDoesNotDowngradeToAProgramPin();')
tray = tray.replace('6 offline tray regression cases', '9 offline tray regression cases')
(here / 'tray-regression.cpp').write_text(tray, encoding='utf-8')
