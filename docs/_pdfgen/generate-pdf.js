// =============================================================================
//  B2S Euresys C++ 샘플 가이드 PDF 생성
//
//  표지에 헤더/푸터가 나오면 어색하므로 2단계 생성 + 병합 :
//    1) 표지(1페이지) — headerTemplate / footerTemplate 없이 생성
//                       전체 HTML 에서 페이지나누기 등 영향을 받지 않게
//                       표지 부분만 추출한 별도 HTML 로 setContent() 후 PDF 화.
//    2) 본문(2페이지~) — headerTemplate (로고) + footerTemplate (자산 + 페이지번호) 포함
//                       원본 HTML 을 그대로 사용하되 pageRanges 로 page2+ 만 추출.
//    3) pdf-lib 로 두 PDF 를 하나로 병합.
// =============================================================================

const puppeteer = require('puppeteer-core');
const fs        = require('fs');
const path      = require('path');
const { PDFDocument } = require('pdf-lib');

const DOCS_DIR   = path.resolve(__dirname, '..');
const HTML_PATH  = path.join(DOCS_DIR, 'B2S_Euresys_Cpp_Samples_Guide.html');
const PDF_PATH   = path.join(DOCS_DIR, 'B2S_Euresys_Cpp_Samples_Guide.pdf');
const LOGO_PATH  = path.join(DOCS_DIR, 'b2s_logo_small.png');

const EDGE_PATH = 'C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe';

const PAGE_W = '210mm';
const PAGE_H = '297mm';

// 원본 HTML 에서 <style>...</style> 와 <div class="cover">...</div> 만 추출해
// 단일 페이지 표지 HTML 을 만든다.
// 이미지(b2s_logo.png) 는 base64 data URI 로 인라인 임베드 — setContent() 환경에서
// 파일 경로 의존성을 제거.
function buildCoverHtml(fullHtml) {
  const styleMatch = fullHtml.match(/<style[^>]*>([\s\S]*?)<\/style>/);
  const css = styleMatch ? styleMatch[1] : '';

  // 표지 div 의 중첩 div 까지 안전하게 추출
  const coverStartIdx = fullHtml.indexOf('<div class="cover">');
  let depth = 0;
  let coverEndIdx = -1;
  const tagRe = /<\/?div[^>]*>/g;
  tagRe.lastIndex = coverStartIdx;
  let m;
  while ((m = tagRe.exec(fullHtml)) !== null) {
    if (m[0].startsWith('</')) {
      depth--;
      if (depth === 0) { coverEndIdx = m.index + m[0].length; break; }
    } else {
      depth++;
    }
  }
  let coverHtml = fullHtml.substring(coverStartIdx, coverEndIdx);

  // b2s_logo.png 를 base64 data URI 로 임베드 — setContent() 환경에서 가장 확실
  const bigLogoBuf = fs.readFileSync(path.join(DOCS_DIR, 'b2s_logo.png'));
  const bigLogoUri = `data:image/png;base64,${bigLogoBuf.toString('base64')}`;
  coverHtml = coverHtml.replace(/src=["']b2s_logo\.png["']/g, `src="${bigLogoUri}"`);

  return `<!DOCTYPE html>
<html lang="ko">
<head>
<meta charset="UTF-8">
<title>Cover</title>
<style>
${css}
/* 표지 전용 — 페이지를 정확히 채움 */
@page { size: 210mm 297mm; margin: 0; }
html, body {
  margin: 0; padding: 0;
  width: 210mm; height: 297mm;
  overflow: hidden;
}
.cover {
  width: 210mm !important;
  height: 297mm !important;
  margin: 0 !important;
  page-break-after: auto !important;
}
</style>
</head>
<body>
${coverHtml}
</body>
</html>`;
}

(async () => {
  // 로고를 base64 data URI 로 (headerTemplate 에 임베드)
  const logoBuf = fs.readFileSync(LOGO_PATH);
  const logoB64 = logoBuf.toString('base64');
  const logoDataUri = `data:image/png;base64,${logoB64}`;

  // 본문용 헤더 — 우상단 로고
  const headerTemplate = `
    <div style="width:100%; padding:0 18mm; box-sizing:border-box; margin-top:8mm;">
      <div style="text-align:right;">
        <img src="${logoDataUri}" style="height:8mm;" />
      </div>
    </div>
  `;

  // 본문용 푸터 — 자산 안내 + 페이지 번호
  const footerTemplate = `
    <div style="width:100%; padding:0 18mm; box-sizing:border-box;
                font-family:'Malgun Gothic', sans-serif; font-size:8pt; color:#888;
                display:flex; justify-content:space-between;">
      <span>본 문서는 B2S 의 자산입니다</span>
      <span style="font-family:Consolas, monospace;">
        <span class="pageNumber"></span> / <span class="totalPages"></span>
      </span>
    </div>
  `;

  console.log('Edge 실행 중...');
  const browser = await puppeteer.launch({
    executablePath: EDGE_PATH,
    headless: 'new',
    args: ['--disable-gpu']
  });

  const page = await browser.newPage();

  // ── 1단계 : 표지 — 표지 전용 HTML 로 setContent ───────────────────────
  console.log('1단계: 표지 PDF 생성 (전용 HTML 사용)');
  const fullHtml = fs.readFileSync(HTML_PATH, 'utf8');
  const coverHtml = buildCoverHtml(fullHtml);

  // 디버그용으로 표지 HTML 저장 (필요 시 확인)
  fs.writeFileSync(path.join(__dirname, '_cover_debug.html'), coverHtml);

  await page.setContent(coverHtml, { waitUntil: 'networkidle0' });
  const coverPdfBytes = await page.pdf({
    width: PAGE_W,
    height: PAGE_H,
    printBackground: true,
    displayHeaderFooter: false,
    margin: { top: '0', bottom: '0', left: '0', right: '0' },
    preferCSSPageSize: true
  });

  // ── 2단계 : 본문(2페이지~) — 원본 HTML, 헤더/푸터 포함 ───────────────
  console.log('2단계: 본문 PDF 생성 (헤더/푸터 포함)');
  await page.goto('file:///' + HTML_PATH.replace(/\\/g, '/'), { waitUntil: 'networkidle0' });
  const bodyPdfBytes = await page.pdf({
    width: PAGE_W,
    height: PAGE_H,
    printBackground: true,
    displayHeaderFooter: true,
    headerTemplate,
    footerTemplate,
    pageRanges: '2-',
    margin: { top: '28mm', bottom: '22mm', left: '18mm', right: '18mm' }
  });

  await browser.close();

  // ── 3단계 : pdf-lib 로 병합 ─────────────────────────────────────────
  console.log('3단계: PDF 병합');
  const merged = await PDFDocument.create();
  const coverDoc = await PDFDocument.load(coverPdfBytes);
  const bodyDoc  = await PDFDocument.load(bodyPdfBytes);

  const coverPages = await merged.copyPages(coverDoc, coverDoc.getPageIndices());
  for (const p of coverPages) merged.addPage(p);

  const bodyPages = await merged.copyPages(bodyDoc, bodyDoc.getPageIndices());
  for (const p of bodyPages) merged.addPage(p);

  const finalBytes = await merged.save();
  fs.writeFileSync(PDF_PATH, finalBytes);

  const stats = fs.statSync(PDF_PATH);
  console.log(`완료: ${(stats.size / 1024).toFixed(1)} KB  (총 ${merged.getPageCount()} 페이지)`);
})();
