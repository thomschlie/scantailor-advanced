// Copyright (C) 2026  Thomas Schlieter
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.
// Based on ConsoleBatch of Scan Tailor 0.9 (Joseph Artsimovich, Petr Kovář).

#ifndef SCANTAILOR_CORE_BATCHPROCESSOR_H_
#define SCANTAILOR_CORE_BATCHPROCESSOR_H_

#include <QString>
#include <QStringList>
#include <functional>
#include <iosfwd>
#include <memory>
#include <optional>
#include <set>
#include <vector>

#include "CompositeTaskFactory.h"
#include "Margins.h"
#include "NonCopyable.h"
#include "OutputFileNameGenerator.h"

class FileNameDisambiguator;
class PageId;
class PageInfo;
class ProjectPages;
class ProjectReader;
class StageSequence;
class ThumbnailPixmapCache;
namespace page_layout {
class Alignment;
}

/**
 * \brief Headless batch processing of a project over the stage sequence.
 *
 * Runs the stages one after another over all pages, like a GUI user who batch-processes
 * each stage in turn (the "Margins" stage needs the content boxes of all pages before
 * the "Output" stage). Before each stage, pages without settings get the default
 * parameters, and content boxes / page orientations are propagated on the same stage
 * changes as in the GUI. Pages that already have settings (e.g. set by hand in the GUI)
 * keep them.
 *
 * Works on a QCoreApplication: without a QApplication, the filters make no option widgets.
 */
class BatchProcessor {
  DECLARE_NON_COPYABLE(BatchProcessor)

 public:
  enum class PageSide { LEFT, RIGHT };

  // --page-side: from the first page of this image file on, single pages alternate anew,
  // starting with this side. The image is a file name (no '/'), matched against the names of
  // the project's image files, or a path (relative to the current directory), matched against
  // their full paths. It must be a single page: split scans set the sides themselves.
  struct PageSideAnchor {
    QString image;
    PageSide side;
  };

  // Which pages get the page layout (stage 5) defaults and options in this run.
  enum class ResetLayout {
    OFF,  // only pages without stage-5 settings
    // Also pages whose settings look automatic: hard margins, alignment and auto margins equal
    // the profile's defaults, or margins and auto margins equal what the options give and the
    // alignment is bottom + left or bottom + right (either side, so mirrored pages get fixed),
    // or auto margins are on for the page and in the profile and the alignment equals the
    // profile's. Margin values are ignored when auto margins are on for the page and in what the
    // options give (the page layout stage recomputes them), so a page an earlier reset set to
    // outer + bottom with an auto-margins profile still counts as automatic.
    // Any other page counts as set by hand and is spared.
    AUTOMATIC,
    ALL  // every page
  };

  // What happened to a page's page layout in the run's first stage >= 5.
  enum class PageLayoutOutcome {
    SET,    // defaults + options set in this run
    KEPT,   // has settings of its own (no reset)
    SPARED  // reset, but the settings look set by hand: kept
  };

  struct Options {
    /** First and last stage to run, as indices into the stage sequence. */
    int startFilter = 0;
    int endFilter = 5;
    /** Pages processed in parallel within a stage. */
    int threads = 1;
    // Layout toggles (select_content::layout::IncludeFlag) set on every page before stage 4;
    // -1 = each page keeps its own.
    int layoutInclude = -1;
    // Page layout (stage 5) for the pages that get its default parameters in this run; pages
    // with settings (e.g. set by hand in the GUI) keep theirs. Applied in the first stage >= 5
    // of the run, on the final page sequence.
    // Hard margins in mm (auto margins off); none = from the profile.
    std::optional<Margins> pageLayoutMarginsMm;
    // Outer + bottom alignment: left pages left+bottom, right pages right+bottom. Left/right
    // as page split gives them; a single page by its position in the page sequence (the first
    // page is a recto: on the right for left-to-right books, on the left for right-to-left).
    // A split scan restarts the alternation: the single page after it gets the other side than
    // its last half (after a right half a left page, after a lone left half a right page).
    bool alignOuterBottom = false;
    // Side of the first single page (with alignOuterBottom); none = right for left-to-right
    // books, left for right-to-left.
    std::optional<PageSide> firstPageSide;
    // Restarts of the alternation (with alignOuterBottom). An image that is not in the project,
    // a file name that matches several, or a split scan makes process() throw before any stage
    // runs; a scan that page split splits in this run (a new project) before stage 5 runs.
    std::vector<PageSideAnchor> pageSideAnchors;
    // Re-set the page layout of pages that already have settings (from the profile defaults and
    // the options above), in the first stage >= 5 of the run.
    ResetLayout resetLayout = ResetLayout::OFF;

    // Progress callbacks, optional. They are never called concurrently,
    // but may be called from worker threads.
    std::function<void(int stage, int numPages)> stageStarted;
    std::function<void(const PageInfo& page)> pageProcessed;
    std::function<void(const PageInfo& page, const QString& error)> pageFailed;
    // Once per page in the run's first stage >= 5, when page layout options or a reset are
    // given; side = the page's left/right as counted (with alignOuterBottom), whether or not it
    // was set; alignment = the page's alignment from now on (the new one if set, else the stored one).
    std::function<void(const PageInfo& page,
                       PageLayoutOutcome outcome,
                       std::optional<PageSide> side,
                       const page_layout::Alignment& alignment)>
        pageLayoutDecided;
  };

  /**
   * New project from image files; pages are split automatically (AUTO_PAGES).
   * forceDpi > 0 replaces the resolution stored in the files (needed when it is missing
   * or wrong); otherwise a file without a usable resolution is an error.
   *
   * \throws std::runtime_error if an image cannot be read.
   */
  BatchProcessor(const QStringList& imageFiles,
                 const QString& outputDir,
                 Qt::LayoutDirection layoutDirection,
                 int forceDpi);

  /**
   * Existing project. An empty outputDir keeps the project's own output directory.
   *
   * \throws std::runtime_error if the project cannot be loaded.
   */
  BatchProcessor(const QString& projectFile, const QString& outputDir);

  ~BatchProcessor();

  /**
   * Runs the stages options.startFilter to options.endFilter.
   * Returns the number of page tasks that failed (0 = all fine).
   *
   * \throws std::runtime_error if the stage range is out of bounds.
   */
  int process(const Options& options);

  bool saveProject(const QString& projectFile) const;

  int numStages() const;

  const std::shared_ptr<ProjectPages>& pages() const { return m_pages; }

  const std::shared_ptr<StageSequence>& stages() const { return m_stages; }

  const OutputFileNameGenerator& outputFileNameGenerator() const { return m_outFileNameGen; }

  /** Deskew fallback on low confidence (issue #15), stored in the project; default on. */
  void setDeskewFallback(bool enabled);

  /**
   * One warning line per page whose automatic deskew or oblique is marked uncertain (issue #15).
   * Returns the number of such pages.
   */
  int printUncertainDeskew(std::ostream& out) const;

 private:
  void init(const QString& outputDir, const std::shared_ptr<FileNameDisambiguator>& disambiguator);

  void enterStage(int stage, int prevStage);

  void applyPageLayoutOptions(const Options& options,
                              const std::set<PageId>& pageIds,
                              const std::vector<std::pair<QString, PageSide>>& anchors) const;

  // The --page-side anchors as (image file path, side); throws std::runtime_error for an image
  // not in the project or a file name that matches several image files.
  std::vector<std::pair<QString, PageSide>> resolvePageSideAnchors(const Options& options) const;

  // Throws std::runtime_error if an anchor names an image that is split into pages now.
  void checkAnchorsNotSplit(const std::vector<std::pair<QString, PageSide>>& anchors) const;

  std::shared_ptr<ProjectPages> m_pages;
  std::shared_ptr<StageSequence> m_stages;
  std::shared_ptr<ThumbnailPixmapCache> m_thumbnailCache;
  OutputFileNameGenerator m_outFileNameGen;
  std::unique_ptr<CompositeTaskFactory> m_taskFactory;
  std::unique_ptr<ProjectReader> m_reader;
};


#endif  // SCANTAILOR_CORE_BATCHPROCESSOR_H_
