/**
 * Makes the feedback form and the private sheet its answers go to. To run once: sign in to the Google account that
 * is to own them, open https://script.new, paste this file, run make() and allow what it asks for. The log then shows
 * the lines for app/src/Feedback.java. tools/feedback/devices.py reads the answers by the titles below: change both.
 *
 * No question takes a file and no address is collected, so nobody has to sign in to answer.
 */
function make() {
  const form = FormApp.create('프레임 보간 의견 보내기', true);
  form.setTitle('프레임 보간 의견 보내기')
      .setDescription('잘 되는 기기와 안 되는 기기를 모으고 문제를 고치는 데 씁니다. 로그인은 필요 없습니다.\n\n'
          + '앱의 앱 정보 > 로그인 없이 보내기로 열면 기기와 진단 기록이 채워져 있습니다. 와이파이 이름이나 주소, 일련번호, 화면 내용, 게임 이름은 기록에 들어가지 않습니다.\n'
          + '답은 만든 사람만 봅니다. 공개해도 된다고 고르면 기기 이름, 칩, 안드로이드와 앱 버전, 결과만 호환 기기 목록에 적습니다.')
      .setCollectEmail(false)
      .setLimitOneResponsePerUser(false)
      .setAllowResponseEdits(false)
      .setPublishingSummary(false)
      .setConfirmationMessage('고맙습니다. 보내 주신 내용은 다음 버전에 참고하겠습니다.');

  choice(form.addMultipleChoiceItem(), '어땠나요?', ['잘 됨', '되지만 문제가 있음', '안 됨']).setRequired(true);
  choice(form.addCheckboxItem(), '어떤 문제인가요?', ['화면이 검게 번쩍임', '연결이 끊김', '설치나 등록이 안 됨', '보간이 켜지지 않음', '느려지거나 fps가 덜 나옴', '번지거나 겹쳐 보임', '앱이나 게임이 멈춤'])
      .setHelpText('잘 되면 비워 두세요.').showOtherOption(true);
  form.addTextItem().setTitle('게임이나 앱 이름').setHelpText('에뮬레이터면 에뮬레이터 이름도 적어 주세요.');
  choice(form.addMultipleChoiceItem(), '얼마나 써 봤나요?', ['10분 이하', '1시간 정도', '며칠 이상']).setRequired(true);
  form.addParagraphTextItem().setTitle('자세히 알려 주세요').setHelpText('언제, 얼마나 자주 생기는지. 사진이나 영상은 다른 곳에 올리고 링크를 적어 주세요.');
  const device = form.addTextItem().setTitle('기기와 앱 버전').setHelpText('앱에서 열면 채워져 있습니다. 예: Retroid Pocket Duo, Android 16, 앱 0.20').setRequired(true);
  const diag = form.addParagraphTextItem().setTitle('진단 기록')
      .setHelpText('앱에서 열면 압축된 기록이 채워져 있으니 그대로 두세요. 비어 있으면 앱의 진단 정보 복사나 설치 도구의 기록 복사를 누르고 붙여 넣으세요.');
  choice(form.addMultipleChoiceItem(), '기기 이름과 결과를 호환 기기 목록에 공개해도 될까요?', ['예', '아니요']).setRequired(true);
  form.addTextItem().setTitle('답을 받을 연락처 (선택)').setHelpText('되물을 것이 있을 때만 쓰고 공개하지 않습니다.');

  const sheet = SpreadsheetApp.create('프레임 보간 의견 (비공개)');
  form.setDestination(FormApp.DestinationType.SPREADSHEET, sheet.getId());

  const filled = form.createResponse().withItemResponse(device.createResponse('DEVICE')).withItemResponse(diag.createResponse('DIAG')).toPrefilledUrl();
  const entry = value => filled.match(new RegExp('(entry\\.\\d+)=' + value + '(&|$)'))[1];
  console.log('FORM   = "' + filled.split('?')[0] + '"\nDEVICE = "' + entry('DEVICE') + '"\nDIAG   = "' + entry('DIAG') + '"\n\n공개됨: ' + form.isPublished()
      + '\n설문지 고치기: ' + form.getEditUrl() + '\n답이 쌓이는 시트: ' + sheet.getUrl());
}

function choice(item, title, names) {
  return item.setTitle(title).setChoices(names.map(n => item.createChoice(n)));
}
